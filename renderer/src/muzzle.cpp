// Muzzle flash light: every shot that is not silenced lights the room around it for a few hundredths of a
// second, whoever fires. The game places a small lamp at the muzzle (4 feet of reach, on corners of polygons only);
// that call tells us when and where. Walls and doors stop our light: for every shot the game's own line test
// measures how far it is to the next wall all around (see Flashes in shader_src.h).
#include "qol.h"
#include <math.h>
#include <stdio.h>

namespace flare {

int g_strength;                                                 // per cent, 0 = the game's own
static bool g_ok, g_mine;
static double g_scanMs; static int g_scans, g_seen;             // for the test rig
static int g_hold, g_open, g_others; static uint8_t* g_me;

struct Slot { bool on, shown, probed; uint8_t* who; double t; float at[3], probe[3], power; };
static Slot g_slot[be::FLASHES];

static double Now() {
    static LARGE_INTEGER f; LARGE_INTEGER n;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&n); return (double)n.QuadPart / f.QuadPart;
}
static float Dist(const float* a, const float* b) { float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2]; return sqrtf(x * x + y * y + z * z); }

static void Shot(uint8_t* who, const float* pos) {
    Slot* s = nullptr; if (who == g_me) who = (uint8_t*)&g_mine;
    for (auto& k : g_slot) if (k.on && (k.who == who || Dist(k.at, pos) < 30)) s = &k;      // (alone, host and client both report it)
    if (!s) for (auto& k : g_slot) if (!k.on) s = &k;
    if (!s) { s = g_slot; for (auto& k : g_slot) if (k.t < s->t) s = &k; }
    if (s->on && !s->shown && s->who != who) return;            // the same shot, not drawn yet
    if (!s->on || Dist(s->probe, pos) > 5) s->probed = false;
    s->on = true; s->shown = false; s->who = who; s->t = Now(); memcpy(s->at, pos, 12);
    s->power = 0.85f + (rand() % 100) * 0.003f;                 // no two alike
    g_seen++;
}

static int g_fire, g_say;
static void OthersFire(int kind) {                              // test rig: the game's own shot effect, on the characters it shows; only works while the game is at it
    float eye[3]; if (!tags::Me(eye)) return;
    uint8_t* e = QolEngine(); int found = 0;
    const int at[2][3] = {{0x4d8, 0x4040, 0x8040}, {0x4d4, 0x409c, 0x809c}};
    for (auto& a : at) {
        uint8_t* s = *(uint8_t**)(e + a[0]); if (!s || !Readable(s, a[2] + 4)) continue;
        int n = *(int*)(s + a[2]);
        for (int i = 0; i < n && n < 0x1000; i++) {
            uint8_t* w = ((uint8_t**)(s + a[1]))[i]; uint8_t* c = Readable(w, 0x38) ? *(uint8_t**)(w + 0x34) : nullptr;
            if (!Readable(c, 0xfbc) || !((int(__thiscall*)(void*, const char*))0x434780)(c, "Char") || c[0xb30] != kind) continue;
            float d = Dist((float*)(c + 0x1c), eye); if (d > 500 || d < 40) continue;
            uint8_t** items = *(uint8_t***)(c + 0x8fc); uint8_t* gun = Readable(items + c[0x914], 4) ? items[c[0x914]] : nullptr;
            if (!Readable(gun, 0x224) || *(uint8_t**)(gun + 0x2c) != c || !*(void**)(gun + 0x168) || *(uint32_t*)(gun + 0x138) > 200 || !Readable(*(void**)(gun + 0x220), 0x40)) continue;
            int was = g_seen; found++; ((void(__thiscall*)(void*, int))0x61fbc0)(gun, 0);
            Log("flare: %.20s in list %x fires: %s", (char*)w + 0x12, a[0], g_seen > was ? "seen" : "nothing (silenced?)");
        }
    }
    if (!found) Log("flare: nobody there to fire");
}
static void __fastcall PlaceLamp(uint8_t* lamp, void*, const float* pos, const float* colour, float range, const float* from) {
    static const float black[3] = {};
    if (g_strength > 0 && fabsf(pos[0]) < 1e6f && fabsf(pos[1]) < 1e6f && fabsf(pos[2]) < 1e6f) { Shot(lamp - 0x984, pos); colour = black; }
    if (g_say > 0) { g_say--; Log("flare: %p at %.0f %.0f %.0f, frame %u, %.3f s", lamp - 0x984, pos[0], pos[1], pos[2], be::g_presents, Now()); }
    typedef void(__thiscall * Fn)(void*, const float*, const float*, float, const float*);
    ((Fn)0x472f70)(lamp, pos, colour, range, from);
    if (g_fire) { int k = g_fire; g_fire = 0; OthersFire(k); }
}

// Distance to the next wall or closed door from here, or `far_`
static float Wall(const float* a, const float* dir, float far_) {
    float r[20] = {}; r[4] = 1e8f;
    float from[3] = {a[0], a[1], a[2]}, to[3] = {a[0] + dir[0] * far_, a[1] + dir[1] * far_, a[2] + dir[2] * far_};
    ((void(__cdecl*)(float*, float*, float*, void*, int, int))0x46f8b0)(r, from, to, nullptr, 0x210000 | 0x9a, 1);
    return r[4] < 1e8f ? sqrtf(r[4]) : far_;
}
static void Probe(int i) {
    const int N = be::FLASH_MAP; static float map[N * N];
    double t = Now();
    for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) {   // directions as an unfolded octahedron
        float u = (x + 0.5f) / N * 2 - 1, v = (y + 0.5f) / N * 2 - 1, w = 1 - fabsf(u) - fabsf(v);
        if (w < 0) { float a = (1 - fabsf(v)) * (u < 0 ? -1 : 1), b = (1 - fabsf(u)) * (v < 0 ? -1 : 1); u = a; v = b; }
        float l = sqrtf(u * u + v * v + w * w), d[3] = {u / l, v / l, w / l};
        map[y * N + x] = g_open ? 700 : Wall(g_slot[i].at, d, 700);
    }
    be::SetFlashMap(i, map);
    memcpy(g_slot[i].probe, g_slot[i].at, 12); g_slot[i].probed = true;
    g_scanMs += (Now() - t) * 1000; g_scans++;
}

// Where the camera is, asked for while the room is being drawn (reflections have a camera of their own)
static const float* g_M; static const float* g_K;
static void View(be::FlashView* v) {
    const float* M = g_M;                                       // world -> camera, scaled
    if (!memcmp(v->M, M, 48)) return;
    memcpy(v->M, M, 48);
    for (int j = 0; j < 3; j++) {
        float s = sqrtf(M[j] * M[j] + M[3 + j] * M[3 + j] + M[6 + j] * M[6 + j]); if (!(s > 1e-4f)) s = 1;
        for (int k = 0; k < 4; k++) v->cam[j][k] = M[3 * k + j] / s;
        v->px[j] = 1 / s;
    }
    v->cx = g_K[0]; v->cy = g_K[1]; v->px[0] /= g_K[2]; v->px[1] /= g_K[3];
}

float Mine() {                                                  // how much of it falls on the player's own hands
    if (g_strength <= 0) return 0;
    float p = 0; for (auto& s : g_slot) if (s.on && s.probed && s.who == (uint8_t*)&g_mine) p = s.power * g_strength / 100;
    return p;
}

static float Fade(double age) { return age < 0.018 ? 1 : expf(-(float)(age - 0.018) / 0.024f); }

void FrameStart() {
    be::Flash f[be::FLASHES] = {}; bool any = false;
    for (auto& s : g_slot) any |= s.on;
    if (!any) { be::SetFlashes(nullptr, nullptr); return; }
    float eye[3]; uint8_t* me = nullptr; uint8_t* r = QolRenderer();
    if (g_strength > 0 && g_ok && HudSeenRecently() && r && Readable(r, 0x80) && Readable(*(void**)(r + 0x7c), 0x5c) && *(float*)(r + 0x4c) > 10) me = tags::Me(eye);
    if (!me) { for (auto& s : g_slot) s.on = false; be::SetFlashes(nullptr, nullptr); return; }
    g_me = me;
    g_M = (const float*)(*(uint8_t**)(r + 0x7c) + 0x2c); g_K = (const float*)(r + 0x44);
    double now = Now(); bool measured = false;
    for (int i = 0; i < be::FLASHES; i++) {
        Slot& s = g_slot[i];
        if (!s.on) continue;
        if (!s.shown && measured) continue;                     // one per picture: with many shots at once some wait a moment
        if (!s.shown) {
            s.shown = true; if (s.who != me && s.who != (uint8_t*)&g_mine) g_others++; s.t = now;                          // the first picture always has all of it
            if (s.who == me || Dist(s.at, eye) < 34) s.who = (uint8_t*)&g_mine;
            if (s.who == (uint8_t*)&g_mine) {                   // ours: at the end of the barrel we see, but never inside a wall
                const float* M = g_M; float rt[3], up[3], fw[3], l[3];
                for (int j = 0; j < 3; j++) l[j] = sqrtf(M[j] * M[j] + M[3 + j] * M[3 + j] + M[6 + j] * M[6 + j]);
                for (int k = 0; k < 3; k++) { rt[k] = M[3 * k] / l[0]; up[k] = M[3 * k + 1] / l[1]; fw[k] = M[3 * k + 2] / l[2]; }
                float w = Wall(eye, fw, 40) - 7; if (w > 30) w = 30; if (w < 2) w = 2;
                for (int k = 0; k < 3; k++) s.at[k] = eye[k] + fw[k] * w + rt[k] * 3 - up[k] * 4;
                if (Dist(s.probe, s.at) > 5) s.probed = false;
            }
        }
        double age = g_hold ? 0 : now - s.t;
        if (age > 0.11 || Dist(s.at, eye) > 3500) { s.on = false; continue; }
        if (!s.probed) { Probe(i); measured = true; }
        memcpy(f[i].at, s.at, 12);
        f[i].power = 1.5f * s.power * Fade(age) * g_strength / 100;
    }
    be::SetFlashes(f, View);
}
void WorldDone() { be::SetFlashes(nullptr, nullptr); }

void Init() {
    g_strength = IniInt("MuzzleFlash", "Light", 0);
    if (g_strength < 0) g_strength = 0; if (g_strength > 300) g_strength = 300;
    const uintptr_t at = 0x6203d9;
    if (!Readable((void*)at, 5) || memcmp((void*)at, "\xe8\x92\x2b\xe5\xff", 5) || memcmp((void*)0x61ff86, "\x8b\x46\x2c\x8d\x50\x1c\x8d\xb8\x84\x09", 10)
        || memcmp((void*)0x46f8b0, "\x81\xec\x88\x00", 4)) { Log("muzzle flash light: this swat.exe build is not recognised - off"); return; }
    uint8_t call[5] = {0xe8}; int32_t rel = (int32_t)((uintptr_t)&PlaceLamp - (at + 5));
    memcpy(call + 1, &rel, 4);
    g_ok = WriteCode(at, call, 5);
    Log("muzzle flash light: %d%%", g_strength);
}

void Tune(const char* s) {
    float x, y, z;
    if (!strncmp(s, "hold ", 5)) { g_hold = atoi(s + 5); }      // flashes stay
    else if (!strncmp(s, "open ", 5)) { g_open = atoi(s + 5); for (auto& k : g_slot) k.on = false; }   // 1 = as if there were no walls
    else if (sscanf(s, "at %f %f %f", &x, &y, &z) == 3) { float p[3] = {x, y, z}; Shot((uint8_t*)(uintptr_t)(16 + g_seen), p); }
    else if (!strncmp(s, "me ", 3)) {                           // as if fired from where the camera is, so far ahead and to the right
        float eye[3]; if (!tags::Me(eye)) return; x = 60; y = 0; sscanf(s + 3, "%f %f", &x, &y);
        const float* M = (const float*)(*(uint8_t**)(QolRenderer() + 0x7c) + 0x2c); float p[3];
        for (int k = 0; k < 3; k++) p[k] = eye[k] + M[3 * k + 2] * x + M[3 * k] * y;
        Shot((uint8_t*)(uintptr_t)(16 + g_seen), p);
    }
    else if (!strncmp(s, "fire ", 5)) g_fire = atoi(s + 5);     // with my next shot everyone else of this kind close by fires (1 officers, 3 suspects)
    else if (!strncmp(s, "log ", 4)) g_say = atoi(s + 4);       // name the next so many
    else if (!strncmp(s, "say", 3)) { Log("flare: %d shots reported, %d by others, %d scans, %.2f ms each", g_seen, g_others, g_scans, g_scans ? g_scanMs / g_scans : 0); g_scanMs = g_scans = g_seen = g_others = 0;
        for (auto& k : g_slot) if (k.on) Log("  %p at %.0f %.0f %.0f", k.who, k.at[0], k.at[1], k.at[2]); }
    else g_strength = atoi(s);
}
}  // namespace flare
