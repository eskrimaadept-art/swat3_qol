// dsound.dll stand-in: passes every DirectSound call to the real system dsound.dll, and on load
// patches two spots in swat.exe for the ragdoll:
//   0x5744c0  skin update (thiscall skin instance): we pose dead bodies just before the game
//             turns the bones into the mesh
//   0x61cbb0  bullet hit on a character: we note where and from which direction
#include "rag.h"
#include <stdio.h>
#include <stdarg.h>

RagConfig g_rc;
char g_dir[MAX_PATH];
uintptr_t g_fnIsClass = 0x434780, g_fnFk = 0x573bb0, g_fnTrace = 0x46f8b0;
static FILE* g_log;

void Log(const char* fmt, ...) {
    if (!g_log) return;
    va_list a; va_start(a, fmt);
    vfprintf(g_log, fmt, a);
    va_end(a);
    fputc('\n', g_log);
    fflush(g_log);
}

uintptr_t TestAddr(const char* env, uintptr_t def) {
    char buf[32];
    if (GetEnvironmentVariableA(env, buf, sizeof(buf))) { uintptr_t v = strtoul(buf, nullptr, 16); if (v) return v; }
    return def;
}

// ---- pass-through to the real dsound.dll --------------------------------------------------
static HMODULE g_real;
static FARPROC Real(const char* name) {
    if (!g_real) {
        char path[MAX_PATH];
        UINT n = GetSystemDirectoryA(path, MAX_PATH);
        if (!n || n > MAX_PATH - 12) return nullptr;
        strcat(path, "\\dsound.dll");
        g_real = LoadLibraryA(path);
        if (!g_real) { Log("could not load the system dsound.dll (%s)", path); return nullptr; }
    }
    return GetProcAddress(g_real, name);
}
#define PASS(name, ret, params, args)                                         \
    extern "C" ret WINAPI name params {                                       \
        typedef ret(WINAPI * Fn) params;                                      \
        Fn fn_ = (Fn)Real(#name);                                             \
        return fn_ ? fn_ args : (ret)0x80004005;                              \
    }
PASS(DirectSoundCreate, HRESULT, (void* a, void* b, void* c), (a, b, c))
PASS(DirectSoundEnumerateA, HRESULT, (void* a, void* b), (a, b))
PASS(DirectSoundEnumerateW, HRESULT, (void* a, void* b), (a, b))
PASS(DllCanUnloadNow, HRESULT, (), ())
PASS(DllGetClassObject, HRESULT, (void* a, void* b, void* c), (a, b, c))
PASS(DirectSoundCaptureCreate, HRESULT, (void* a, void* b, void* c), (a, b, c))
PASS(DirectSoundCaptureEnumerateA, HRESULT, (void* a, void* b), (a, b))
PASS(DirectSoundCaptureEnumerateW, HRESULT, (void* a, void* b), (a, b))
PASS(GetDeviceID, HRESULT, (void* a, void* b), (a, b))
PASS(DirectSoundFullDuplexCreate, HRESULT,
     (void* a, void* b, void* c, void* d, void* e, DWORD f, void* g, void* h, void* i, void* j), (a, b, c, d, e, f, g, h, i, j))
PASS(DirectSoundCreate8, HRESULT, (void* a, void* b, void* c), (a, b, c))
PASS(DirectSoundCaptureCreate8, HRESULT, (void* a, void* b, void* c), (a, b, c))

// ---- hooks --------------------------------------------------------------------------------
extern "C" void* g_skinBack;   // copy of the replaced instructions + jump back
extern "C" void* g_hitBack;
void* g_skinBack;
void* g_hitBack;
extern "C" void RagSkinStub();
extern "C" void RagHitStub();
asm(".text\n"
    ".globl _RagSkinStub\n"
    "_RagSkinStub:\n"            // ecx = skin instance
    "  push %ecx\n"
    "  push %ecx\n"
    "  call _RagOnSkin\n"
    "  add $4, %esp\n"
    "  pop %ecx\n"
    "  jmp *_g_skinBack\n"
    ".globl _RagHitStub\n"
    "_RagHitStub:\n"             // ecx = bullet record, stack: character, flag, wound x, y, z
    "  push %ecx\n"
    "  lea 8(%esp), %eax\n"
    "  push %eax\n"
    "  push %ecx\n"
    "  call _RagOnHit\n"
    "  add $8, %esp\n"
    "  pop %ecx\n"
    "  jmp *_g_hitBack\n");

// Put a jump to `stub` over the first n bytes at `at` (whole instructions), keeping a copy of
// them followed by a jump back.
static bool Detour(uintptr_t at, int n, void* stub, void** back) {
    uint8_t* tramp = (uint8_t*)VirtualAlloc(nullptr, 32, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!tramp) return false;
    memcpy(tramp, (void*)at, n);
    tramp[n] = 0xe9;
    *(int32_t*)(tramp + n + 1) = (int32_t)(at + n - ((uintptr_t)tramp + n + 5));
    DWORD old;
    if (!VirtualProtect((void*)at, n, PAGE_EXECUTE_READWRITE, &old)) return false;
    *back = tramp;
    uint8_t* p = (uint8_t*)at;
    p[0] = 0xe9;
    *(int32_t*)(p + 1) = (int32_t)((uintptr_t)stub - (at + 5));
    for (int i = 5; i < n; i++) p[i] = 0x90;
    VirtualProtect((void*)at, n, old, &old);
    FlushInstructionCache(GetCurrentProcess(), (void*)at, n);
    return true;
}

static float IniFloat(const char* ini, const char* key, const char* def, float lo, float hi) {
    char buf[32];
    GetPrivateProfileStringA("Ragdoll", key, def, buf, sizeof(buf), ini);
    float v = (float)atof(buf);
    return v < lo ? lo : v > hi ? hi : v;
}

static bool Matches(uintptr_t at, const char* bytes, int n) { return Readable((void*)at, n) && !memcmp((void*)at, bytes, n); }

extern "C" BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID) {
    if (reason != DLL_PROCESS_ATTACH) return TRUE;
    DisableThreadLibraryCalls(h);
    GetModuleFileNameA(nullptr, g_dir, MAX_PATH);
    char* slash = strrchr(g_dir, '\\');
    if (slash) slash[1] = 0; else g_dir[0] = 0;
    char path[MAX_PATH];
    _snprintf(path, MAX_PATH, "%sswat3ragdoll.log", g_dir); path[MAX_PATH - 1] = 0;
    g_log = fopen(path, "w");
    Log("swat3ragdoll %s (rebuilt: ragdoll with joint limits)", RAGDOLL_VERSION);
    _snprintf(path, MAX_PATH, "%sswat3ragdoll.ini", g_dir); path[MAX_PATH - 1] = 0;
    g_rc.enabled = GetPrivateProfileIntA("Ragdoll", "Enabled", 1, path);
    g_rc.delay = IniFloat(path, "Delay", "0.15", 0, 10);
    g_rc.gravity = IniFloat(path, "Gravity", "1.0", 0, 3);
    g_rc.friction = IniFloat(path, "Friction", "0.6", 0, 1);
    g_rc.includeDowned = GetPrivateProfileIntA("Ragdoll", "IncludeDowned", 0, path);
    g_rc.bulletPush = IniFloat(path, "BulletPush", "1.0", 0, 10);
    g_rc.alreadyLying = GetPrivateProfileIntA("Ragdoll", "AlreadyLying", 0, path);
    g_rc.stumble = IniFloat(path, "Stumble", "1.0", 0, 3);
    if (!g_rc.enabled) { Log("disabled in swat3ragdoll.ini - sound pass-through only"); return TRUE; }

    g_fnIsClass = TestAddr("RAG_TEST_ISCLASS", g_fnIsClass);
    g_fnFk = TestAddr("RAG_TEST_FK", g_fnFk);
    g_fnTrace = TestAddr("RAG_TEST_TRACE", g_fnTrace);
    uintptr_t skin = TestAddr("RAG_TEST_SKINFN", 0x5744c0), hit = TestAddr("RAG_TEST_HITFN", 0x61cbb0);
    bool known = Matches(skin, "\x83\xec\x34\x56\x8b\x74\x24\x3c", 8) &&
                 (g_fnIsClass != 0x434780 || Matches(g_fnIsClass, "\x8b\x01\x56\x57", 4)) &&
                 (g_fnFk != 0x573bb0 || Matches(g_fnFk, "\x64\xa1\x00\x00\x00\x00\x6a\xff", 8)) &&
                 (g_fnTrace != 0x46f8b0 || Matches(g_fnTrace, "\x81\xec\x88\x00\x00\x00", 6));
    if (!known) { Log("this is not a SWAT 3 exe this DLL knows (code at %p differs) - doing nothing", (void*)skin); return TRUE; }
    if (!Detour(skin, 8, (void*)RagSkinStub, &g_skinBack)) { Log("could not patch the game code"); return TRUE; }
    const char* push = "off";
    if (g_rc.bulletPush > 0) {
        if (Matches(hit, "\x6a\xff\x68", 3)) {
            if (Detour(hit, 7, (void*)RagHitStub, &g_hitBack)) push = "on";
        } else Log("bullet hit code at %p not recognised - no bullet push", (void*)hit);
    }
    Log("bullet push: %s", push);
    Log("hook installed: delay %.2f s, gravity %.2f, friction %.2f, stumble %.1f%s", g_rc.delay, g_rc.gravity, g_rc.friction, g_rc.stumble,
        g_rc.includeDowned ? ", downed characters too" : "");
    return TRUE;
}
