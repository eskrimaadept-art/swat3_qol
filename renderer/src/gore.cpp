// Bullet wounds and blood on people. The game already does all the work (a mark stuck to the body where
// the round goes in, another where it leaves, an effect when a body is hit), but its own data only has a
// small stain and no effect. Here it is given better ones: extra entries for its sprite and effect lists
// and the pictures for them, all handed over from memory, so that no game or mod file is touched.
// The game's own Blood option still decides whether there is any.
#include "qol.h"
#include "gore_art.h"
#include "hooks.h"
#include <stdio.h>

namespace gore {
static int g_on = 0;
static bool g_modBlood, g_asked;                // a mod brings its own spurts (BlueLight, UBA): leave those
static int g_hits, g_exits;

typedef const char*(__thiscall* MarkFn)(void* armor, int part, int size);
typedef void(__cdecl* EffectFn)(int id, float* pos, float* dir, const char* params);
typedef void(__cdecl* SpawnFn)(const char* name, const float* pos, const float* dir, const char* params);
static const EffectFn kEffect = (EffectFn)0x517160;
static const SpawnFn kSpawn = (SpawnFn)0x517120;
static const MarkFn kEntry = (MarkFn)0x40a040, kExit = (MarkFn)0x40a0a0;
typedef int(__cdecl* IntFn)();
static const IntFn kBloodOn = (IntFn)0x42e140, kPaintball = (IntFn)0x42e270;

// ---- files that exist only in memory ------------------------------------------------------------
static const int kVariants = 3, kFrames = 5, kLights = 4;            // blood in the air is not lit by the game: one set per brightness
static const float kLight[kLights] = {0.22f, 0.42f, 0.68f, 1};
struct File { char name[32]; uint8_t* data; int size; };
static File g_files[kVariants * kFrames * 2 + kLights * 4]; static int g_nFiles;

static uint8_t* NewPicture(const char* name, int n) {
    File& f = g_files[g_nFiles++];
    lstrcpynA(f.name, name, sizeof(f.name)); f.size = 18 + n * n * 4 + 26; f.data = (uint8_t*)calloc(1, f.size);
    f.data[2] = 2; f.data[12] = f.data[14] = (uint8_t)n; f.data[13] = f.data[15] = (uint8_t)(n >> 8); f.data[16] = 32; f.data[17] = 8;
    return f.data + 18;
}
static void Dim(uint8_t* p, int n, float k) { for (int i = 0; i < n * n; i++, p += 4) for (int j = 0; j < 3; j++) p[j] = (uint8_t)(p[j] * k); }
static void Paint() {
    if (g_nFiles) return;
    char name[32];
    for (int e = 0; e < 2; e++) for (int v = 0; v < kVariants; v++) for (int k = 0; k < kFrames; k++) {
        wsprintfA(name, "s3g_%s%d_%d.tga", e ? "out" : "in", v, k);
        gore_art::Wound(NewPicture(name, 128), 128, 11 + v * 17 + e * 101, e == 1, k / float(kFrames - 1));
    }
    for (int l = 0; l < kLights; l++) for (int v = 0; v < 2; v++) {
        wsprintfA(name, "s3g_mist%d%d.tga", v, l); uint8_t* m = NewPicture(name, 64); gore_art::Mist(m, 64, 5 + v * 2); Dim(m, 64, kLight[l]);
        wsprintfA(name, "s3g_drop%d%d.tga", v, l); uint8_t* d = NewPicture(name, 32); gore_art::Drop(d, 32, 5 + v); Dim(d, 32, kLight[l]);
    }
}
static File* Find(const char* path) {
    if (!path) return nullptr;
    const char* n = path; for (const char* p = path; *p; p++) if (*p == '\\' || *p == '/') n = p + 1;
    if (_strnicmp(n, "s3g_", 4)) return nullptr;
    for (int i = 0; i < g_nFiles; i++) if (!_stricmp(g_files[i].name, n)) return &g_files[i];
    return nullptr;
}
// the game's own "file held in memory" object, over data that stays ours
static void* MemFile(const void* data, int size) {
    uint32_t* f = (uint32_t*)((void*(__cdecl*)(int))0x555a50)(0x20);
    if (!f) return nullptr;
    memset(f, 0, 0x20); f[0] = 0x65d7d8;
    ((void(__thiscall*)(void*, const void*, int, int, int))0x560190)(f, data, size, 0, 1);
    return f;
}
typedef void*(__thiscall* OpenFn)(void*, const char*);
typedef int(__thiscall* ExistsFn)(void*, const char*, int, int);
static OpenFn g_open; static ExistsFn g_exists; static uint32_t g_vt[33];
static void* __fastcall Open(void* fs, void*, const char* name) {
    if (File* f = Find(name)) return MemFile(f->data, f->size);
    return g_open(fs, name);
}
static int __fastcall Exists(void* fs, void*, const char* name, int a, int b) {
    if (Find(name)) { if (a) *(char*)a = 0; return 1; }
    return g_exists(fs, name, a, b);
}
static bool HookFiles() {
    uint8_t* globals = *(uint8_t**)0x6b0448;
    uint32_t* fs = Readable(globals, 8) ? *(uint32_t**)(globals + 4) : nullptr;
    if (!Readable(fs, 4) || !Readable((void*)(fs[0] - 4), sizeof(g_vt))) return false;
    if (fs[0] == (uint32_t)(uintptr_t)(g_vt + 1)) return true;
    memcpy(g_vt, (void*)(fs[0] - 4), sizeof(g_vt));                         // (with the entry before it: the class's name)
    g_open = (OpenFn)(uintptr_t)g_vt[2]; g_exists = (ExistsFn)(uintptr_t)g_vt[4];
    g_vt[2] = (uint32_t)(uintptr_t)Open; g_vt[4] = (uint32_t)(uintptr_t)Exists;
    fs[0] = (uint32_t)(uintptr_t)(g_vt + 1);
    return true;
}

// ---- entries for the game's lists ---------------------------------------------------------------
static void Feed(void* table, char* text) {
    void* f = MemFile(text, lstrlenA(text));
    if (!f) return;
    ((void(__thiscall*)(void*, void*, int))(*(uint32_t**)table)[2])(table, f, 1);
    ((void*(__thiscall*)(void*, int))(*(uint32_t**)f)[0])(f, 1);
}
static char g_sprites[4000], g_effects[12000];
static void Add(char* to, const char* fmt, ...) {
    va_list a; va_start(a, fmt); char* e = to + lstrlenA(to); vsprintf(e, fmt, a); strcat(e, "\r\n"); va_end(a);      // the game wants \r\n
}
typedef void(__thiscall* ModsFn)(void*, void*);
static void __fastcall Sprites(void* mods, void*, void* table) {
    ((ModsFn)0x42a440)(mods, table);
    if (!HookFiles()) { Log("wounds: the game's files could not be reached - off"); g_on = 0; return; }
    Paint();
    char* s = g_sprites; s[0] = 0;
    Add(s, "Sprites"); Add(s, "{");
    for (int v = 0; v < kVariants; v++) {
        Add(s, "s3g_in%d s3g_in%d_ %d facing 0.7 0 5 5 0 255 blend", v, v, kFrames);
        Add(s, "s3g_big%d s3g_in%d_ %d facing 0.6 0 6.5 6.5 0 255 blend", v, v, kFrames);
        Add(s, "s3g_out%d s3g_out%d_ %d facing 0.6 0 7.5 7.5 0 255 blend", v, v, kFrames);
    }
    for (int l = 0; l < kLights; l++) for (int v = 0; v < 2; v++) {
        Add(s, "s3g_mist%d%d s3g_mist%d%d 1 facing 0 1 5 5 0 200 normal", v, l, v, l);
        Add(s, "s3g_fog%d%d s3g_mist%d%d 1 facing 0 1 9 9 0 200 normal", v, l, v, l);
        Add(s, "s3g_drop%d%d s3g_drop%d%d 1 facing 0 1 0.9 0.9 0 255 normal", v, l, v, l);
    }
    Add(s, "}");
    Feed(table, s);
    Log("wounds: %d pictures drawn, sprites added", g_nFiles);
}
static void __fastcall Effects(void* mods, void*, void* table) {
    ((ModsFn)0x42a3e0)(mods, table);
    char* s = g_effects; s[0] = 0;
    Add(s, "Effects"); Add(s, "{");
    for (int l = 0; l < kLights; l++) {
        Add(s, "s3g_hit%d MultiEffects (0=s3g_hit_mist%d,1=s3g_hit_drops%d,2=s3g_hit_fall%d)", l, l, l, l);
        Add(s, "s3g_hit_mist%d SpriteExp (sprite=s3g_mist0%d,count=5,minrange=1,maxrange=9,minlife=0.12,maxlife=0.32,factor=0.5,drift=0 -6 0,spread=70,fade=1)", l, l);
        Add(s, "s3g_hit_drops%d SpriteExp (sprite=s3g_drop0%d,count=12,minrange=6,maxrange=26,minlife=0.2,maxlife=0.5,factor=0.6,drift=0 -40 0,spread=80,trace=1)", l, l);
        Add(s, "s3g_hit_fall%d SpriteExp (sprite=s3g_drop1%d,count=6,minrange=2,maxrange=10,minlife=0.4,maxlife=0.9,factor=0.9,drift=0 -70 0,spread=120,trace=1)", l, l);
        Add(s, "s3g_exit%d MultiEffects (0=s3g_exit_mist%d,1=s3g_exit_mist2%d,2=s3g_exit_drops%d,3=s3g_exit_fall%d)", l, l, l, l, l);
        Add(s, "s3g_exit_mist%d SpriteExp (sprite=s3g_fog0%d,count=6,minrange=3,maxrange=20,minlife=0.15,maxlife=0.4,factor=0.5,drift=0 -8 0,spread=45,fade=1)", l, l);
        Add(s, "s3g_exit_mist2%d SpriteExp (sprite=s3g_mist1%d,count=8,minrange=6,maxrange=34,minlife=0.15,maxlife=0.45,factor=0.5,drift=0 -10 0,spread=35,fade=1)", l, l);
        Add(s, "s3g_exit_drops%d SpriteExp (sprite=s3g_drop0%d,count=20,minrange=12,maxrange=58,minlife=0.25,maxlife=0.7,factor=0.6,drift=0 -45 0,spread=55,trace=1)", l, l);
        Add(s, "s3g_exit_fall%d SpriteExp (sprite=s3g_drop1%d,count=10,minrange=4,maxrange=22,minlife=0.4,maxlife=1,factor=0.9,drift=0 -75 0,spread=110,trace=1)", l, l);
    }
    Add(s, "}");
    Feed(table, s);
    g_asked = false;
    Log("wounds: effects added");
}

// ---- a round hits someone (inside the game's handler, 0x61cbb0) ---------------------------------
static float g_pos[3], g_out[3];                // where it went in, and straight away from the body there
static uint32_t g_seed = 1;
static int Pick(int n) { g_seed = g_seed * 1103515245 + 12345 + GetTickCount(); return (g_seed >> 16) % n; }
static bool Bleeds(const char* mark) {          // the game's name for the mark here: none, or a dent in a vest or helmet = no wound
    if (!mark || !*mark || !strcmp(mark, "0")) return false;
    return !_strnicmp(mark, "bl", 2) || !_strnicmp(mark, "wound", 5);        // bleed_sm, bleed_lg; mods: bld_...
}
static bool Spurts() {
    if (!g_asked) {
        int id = 0; ((void(__cdecl*)(const char*, int*))0x42d7f0)("blood_splat_front", &id);
        g_modBlood = id > 0; g_asked = true;
        if (g_modBlood) Log("wounds: a mod brings its own blood spurts - left to it");
    }
    return !g_modBlood;
}
static void Spray(const char* what, const float* pos, const float* out) {
    float light = 1, best = 90 * 90;                                        // the light where the person stands
    if (const Vec<tags::CharView>* cs = tags::Chars(nullptr)) for (auto& c : *cs) {
        float x = *(float*)(c.c + 0x1c) - pos[0], z = *(float*)(c.c + 0x24) - pos[2], d = x * x + z * z;
        if (d < best) { best = d; light = vm::LightAt(*(uint8_t**)(c.c + 0x2dc), pos); }
    }
    int l = light < 0.32f ? 0 : light < 0.55f ? 1 : light < 0.84f ? 2 : 3;
    char name[24]; wsprintfA(name, "%s%d", what, l);
    kSpawn(name, pos, out, nullptr);
    if (g_rig) Log("gore: %s light %.2f", name, light);
}
void Spurt(const float* pos, const float* out) { if (g_on && !kPaintball() && kBloodOn() && Spurts()) Spray("s3g_hit", pos, out); }
static void __cdecl Hit(int id, float* pos, float* dir, const char* params) {
    memcpy(g_pos, pos, 12); memcpy(g_out, pos + 7, 12);
    if (id > 0) kEffect(id, pos, dir, params);
}
static const char* __fastcall Entry(void* armor, void*, int part, int size) {
    const char* mark = kEntry(armor, part, size);
    if (kPaintball() || !kBloodOn() || !Bleeds(mark)) return mark;
    g_hits++;
    if (Spurts()) Spray("s3g_hit", g_pos, g_out);
    if (_strnicmp(mark, "bleed", 5)) return mark;                           // a mod's own wound picture
    if (g_rig) Log("gore: %s part %d size %d", mark, part, size);
    static char name[16]; wsprintfA(name, "s3g_%s%d", size == 2 ? "big" : "in", Pick(kVariants));
    return name;
}
static const char* __fastcall Exit(void* armor, void*, int part, int size) {
    const char* mark = kExit(armor, part, size);
    if (kPaintball() || !kBloodOn() || _strnicmp(mark ? mark : "", "bleed", 5)) return mark;
    static char name[16]; wsprintfA(name, "s3g_out%d", Pick(kVariants));
    return name;
}
// The game paints a mark on a slice of the body only 4 deep, which cuts a wide stain off on a round arm.
static int g_depth = 10;
static void __cdecl Mark(const char* what, const float* pos, const float* into, const char* params) {
    const char* d = params && strstr(params, "=s3g_") ? strstr(params, "depth=4,") : nullptr;
    char s[200];
    if (d && lstrlenA(params) < 180) {
        lstrcpynA(s, params, (int)(d - params) + 1);
        wsprintfA(s + lstrlenA(s), "depth=%d,%s", g_depth, d + 8);
        params = s;
    }
    kSpawn(what, pos, into, params);
}
static void __cdecl ExitMark(const char* what, const float* pos, const float* into, const char* params) {
    Mark(what, pos, into, params);
    if (!strstr(params, "s3g_") && !strstr(params, "=bl")) return;
    g_exits++;
    float out[3] = {-into[0], -into[1], -into[2]};
    if (Spurts()) Spray("s3g_exit", pos, out);
}

void Init() {
    g_on = IniInt("Blood", "Wounds", 0);
    if (!g_on) { Log("wounds: off"); return; }                               // (the game is left exactly as it was)
    struct { uintptr_t at, was; void* now; } calls[] = {{0x407b0f, 0x42a440, (void*)Sprites}, {0x407acf, 0x42a3e0, (void*)Effects},
        {0x61ccdd, 0x517160, (void*)Hit}, {0x61d025, 0x40a040, (void*)Entry}, {0x61d2fc, 0x40a0a0, (void*)Exit}, {0x61d1a3, 0x517120, (void*)Mark}, {0x61d456, 0x517120, (void*)ExitMark}};
    bool ok = Readable((void*)0x61cccb, 2) && *(uint16_t*)0x61cccb == 0x187e && Readable((void*)0x65d7d8, 48) && *(uint32_t*)0x65d7fc == 0x560190;
    for (auto& c : calls) ok = ok && Readable((void*)c.at, 5) && *(uint8_t*)c.at == 0xe8 && c.at + 5 + *(int*)(c.at + 1) == c.was;
    if (!ok) { Log("wounds: this swat.exe build is not recognised - off"); g_on = 0; return; }
    for (auto& c : calls) { int rel = (int)((uintptr_t)c.now - (c.at + 5)); WriteCode(c.at + 1, &rel, 4); }
    WriteCode(0x61cccb, "\x90\x90", 2);                                     // ask even when the ammunition has no effect of its own
    Log("wounds: on");
}

// ---- test rig -----------------------------------------------------------------------------------
static int g_aim, g_bring; static uint8_t* g_who; static float g_spot[3];     // aim: 1 head, 2 chest, 3 legs
void Frame() {
    if (!g_aim && !g_bring) return;
    tags::Projection pr; const Vec<tags::CharView>* cs = tags::Chars(&pr); if (!cs) return;
    float eye[3]; uint8_t* me = tags::Me(eye); if (!me) return;
    const tags::CharView* best = nullptr;
    for (auto& c : *cs) if (g_who ? c.c == g_who : c.c != me && c.active && c.kind == 3 && c.state == 0 && (!best || c.dist < best->dist)) best = &c;
    if (!best) return;
    if (g_bring && !g_who) {                      // stand them in front of me, in the direction I look
        g_who = best->c; uint8_t* v = *(uint8_t**)(QolRenderer() + 0x7c) + 0x2c; float* m = (float*)v;
        float fx = m[2], fz = m[8], l = sqrtf(fx * fx + fz * fz) + 1e-6f;
        g_spot[0] = *(float*)(me + 0x1c) + fx / l * g_bring; g_spot[1] = *(float*)(me + 0x20); g_spot[2] = *(float*)(me + 0x24) + fz / l * g_bring;
        Log("gore: %s brought", best->name);
        memcpy(g_who + 0x1c, g_spot, 12);
    }
    const float* p = g_aim == 1 ? best->head : best->chest;
    if (!g_aim || p[2] < 1) return;
    float yaw = atan2f(p[0], p[2]), pitch = atan2f(p[1] - (g_aim == 1 ? 15 : g_aim == 3 ? 26 : g_aim == 4 ? 34 : 0), p[2]);
    g_lookX += yaw * 40; g_lookY -= pitch * 40;
}
void Tune(const char* s) {
    if (!strncmp(s, "depth ", 6)) g_depth = atoi(s + 6);
    else if (!strncmp(s, "aim ", 4)) g_aim = atoi(s + 4);
    else if (!strncmp(s, "bring ", 6)) { g_bring = atoi(s + 6); g_who = nullptr; }
    else if (!strncmp(s, "say", 3)) {
        Log("gore: hits %d exits %d blood %d", g_hits, g_exits, kBloodOn());
        tags::Projection pr; const Vec<tags::CharView>* cs = tags::Chars(&pr); if (!cs) return;
        for (int i = 0; i < (int)cs->size(); i++) { auto& c = (*cs)[i]; Log("  %s kind %d state %d dist %.0f cam %.0f %.0f %.0f", c.name, c.kind, c.state, c.dist, c.head[0], c.head[1], c.head[2]); }
    }
}
}
