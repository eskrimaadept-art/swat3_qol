// Test rig, off unless the game is started with SWAT3D11_TEST=1: lets a script play the game without
// touching the real mouse, keyboard or window focus. Commands are read from swat3d11_test.txt, one per line:
//   con <console command>    pad <buttons hex> <lx> <ly> <rx> <ry> <lt> <rt>    pad off
//   at <x> <y>    click    key <code>    wait <ms>    shot <name>    say <text>    look    quit
#include "qol.h"
#include "hooks.h"
#include <stdio.h>

namespace rig {
Pad g_padState;
static bool g_on;
static char* g_text; static char* g_pos;
static DWORD g_until;

// The game asks for its stored key with write access, which needs administrator rights; reading is enough
typedef LONG(WINAPI* RegOpenFn)(HKEY, LPCSTR, DWORD, REGSAM, PHKEY);
static RegOpenFn r_open;
static LONG WINAPI h_open(HKEY k, LPCSTR s, DWORD o, REGSAM a, PHKEY out) {
    LONG r = r_open(k, s, o, a, out);
    return r == ERROR_ACCESS_DENIED ? r_open(k, s, o, KEY_READ, out) : r;
}
void Early() {
    if (!GetEnvironmentVariableA("SWAT3D11_TEST", nullptr, 0)) return;
    g_on = g_rig = be::g_offscreen = true;
    Log("TEST RIG on");
    uint8_t* b = (uint8_t*)GetModuleHandleA(nullptr);
    IMAGE_NT_HEADERS* nt = (IMAGE_NT_HEADERS*)(b + ((IMAGE_DOS_HEADER*)b)->e_lfanew);
    void* real = (void*)GetProcAddress(GetModuleHandleA("advapi32.dll"), "RegOpenKeyExA");
    IMAGE_IMPORT_DESCRIPTOR* d = (IMAGE_IMPORT_DESCRIPTOR*)(b + nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress);
    for (; real && d->Name; d++) for (void** t = (void**)(b + d->FirstThunk); *t; t++) if (*t == real) {
        DWORD old; VirtualProtect(t, 4, PAGE_READWRITE, &old);
        r_open = (RegOpenFn)real; *t = (void*)h_open;
        VirtualProtect(t, 4, old, &old);
    }
}

static char g_shot[64];
static void Save(const uint32_t* px, int w, int h) {
    const char* name = g_shot;
    char path[MAX_PATH]; _snprintf(path, MAX_PATH, "%srig_%s.bmp", g_dir, name);
    BITMAPFILEHEADER fh = {0x4d42, (DWORD)(54 + w * h * 4), 0, 0, 54};
    BITMAPINFOHEADER ih = {40, w, -h, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    FILE* f = fopen(path, "wb");
    if (!f) return;
    fwrite(&fh, 14, 1, f); fwrite(&ih, 40, 1, f); fwrite(px, 4, w * h, f); fclose(f);
    Log("rig: shot %s %dx%d", name, w, h);
    g_shot[0] = 0;
}

static void Look() {
    uint8_t* r = QolRenderer(); uint8_t* e = QolEngine();
    Log("rig: look mode %d, ingame %d, orders %d, sens %g, invert %d, projection %g %g", HooksMouseLook(), ctx::InGame(), ctx::Active(),
        e && Readable(e + 0x678, 4) ? *(float*)(e + 0x678) : -1, e && Readable(e + 0x55c, 4) ? *(int*)(e + 0x55c) : -1,
        r && Readable(r, 0x54) ? *(float*)(r + 0x4c) : 0, r && Readable(r, 0x54) ? *(float*)(r + 0x50) : 0);
    const Vec<tags::CharView>* cs = ctx::InGame() ? tags::Chars(nullptr) : nullptr;
    int left = 40;
    if (cs) for (auto& c : *cs) if (left-- > 0) Log("rig: char %p %s role %d eye %.0f state %d at %.0f %.0f %.0f, camera %.0f %.0f %.0f", c.c, c.name, c.role, *(float*)(c.c + 0x9d4), c.state,
        *(float*)(c.c + 0x1c), *(float*)(c.c + 0x20), *(float*)(c.c + 0x24), c.chest[0], c.chest[1], c.chest[2]);
}

void Frame() {
    if (!g_on) return;
    gore::Frame();
    char path[MAX_PATH]; _snprintf(path, MAX_PATH, "%sswat3d11_test.txt", g_dir);
    if (!g_text) {
        static DWORD next;
        if ((int)(GetTickCount() - next) < 0) return;
        next = GetTickCount() + 100;
        FILE* f = fopen(path, "rb");
        if (!f) return;
        g_text = (char*)calloc(1, 65536);
        fread(g_text, 1, 65535, f); fclose(f);
        DeleteFileA(path);
        g_pos = g_text; g_until = 0;
    }
    if (g_shot[0]) return;                     // being taken
    while (*g_pos) {
        if (g_until) { if ((int)(GetTickCount() - g_until) < 0) return; g_until = 0; }
        char* l = g_pos;
        char* e = strchr(l, '\n');
        if (e) { *e = 0; g_pos = e + 1; } else g_pos = l + strlen(l);
        l[strcspn(l, "\r")] = 0;
        int x, y;
        if (!strncmp(l, "con ", 4)) menu::Typed(l + 4);
        else if (!strncmp(l, "pad off", 7)) g_padState = Pad();
        else if (!strncmp(l, "pad ", 4)) {
            unsigned b = 0; Pad p = {}; p.on = true;
            sscanf(l + 4, "%x %f %f %f %f %f %f", &b, &p.lx, &p.ly, &p.rx, &p.ry, &p.lt, &p.rt); p.buttons = (uint16_t)b;
            g_padState = p;
        } else if (sscanf(l, "at %d %d", &x, &y) == 2) { HooksMoveCursor(-10000, -10000); HooksMoveCursor(x, y); }
        else if (!strncmp(l, "click", 5)) { HooksMouseButton(true); HooksMouseButton(false); }
        else if (!strncmp(l, "key ", 4)) { int k = atoi(l + 4); HooksKey(k, true); HooksKey(k, false); }
        else if (!strncmp(l, "wheel ", 6)) PostMessageA(HooksWindow(), WM_MOUSEWHEEL, MAKEWPARAM(0, (WORD)(short)atoi(l + 6)), 0);
        else if (!strncmp(l, "wait ", 5)) { g_until = GetTickCount() + atoi(l + 5); if (!g_until) g_until = 1; }
        else if (!strncmp(l, "shot ", 5)) { lstrcpynA(g_shot, l + 5, sizeof(g_shot)); be::GrabOutput(Save); return; }
        else if (!strncmp(l, "say ", 4)) Log("rig: %s [%u pictures, %u ms]", l + 4, be::g_presents, GetTickCount());
        else if (!strncmp(l, "vm ", 3)) vm::Tune(l + 3);
        else if (!strncmp(l, "order ", 6)) ctx::Tune(l + 6);
        else if (!strncmp(l, "loco ", 5)) loco::Tune(l + 5);
        else if (!strncmp(l, "gore ", 5)) gore::Tune(l + 5);
        else if (!strncmp(l, "doll ", 5)) doll::Tune(l + 5);
        else if (!strncmp(l, "flare ", 6)) flare::Tune(l + 6);
        else if (sscanf(l, "post %d %d", &x, &y) == 2) { g_cfg.fxaa = x; g_cfg.sharpen = y; }
        else if (!strncmp(l, "cuff ", 5)) qc::g_preview = atoi(l + 5) != 0;
        else if (!strncmp(l, "torch ", 6)) torch::g_on = atoi(l + 6);
        else if (!strncmp(l, "vmon ", 5)) vm::g_vm.on = atoi(l + 5);
        else if (!strncmp(l, "look", 4)) Look();
        else if (!strncmp(l, "quit", 4)) PostMessageA(HooksWindow(), WM_CLOSE, 0, 0);
    }
    free(g_text); g_text = nullptr;
    Log("rig: done");
}
}  // namespace rig
