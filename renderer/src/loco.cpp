// Walking and running that fit the ground covered. The game plays each movement clip at its own pace,
// whatever the speed (seen in the game, for the computer's officers too). Here every clip is played for the speed the character really moves at, partly with quicker steps
// and partly with longer ones, so that the feet do not slide. Only what is seen changes: nobody moves
// faster or slower. Works on any clip with a direction in it, so on movement mods too.
#include "qol.h"
#include <math.h>
#include <stdio.h>

namespace loco {
int g_on = 1;
static float g_share = 0.6f;                    // how much of a speed difference goes into quicker steps
static float g_react = 0.07f;                    // seconds to follow a change of speed
static float g_maxRate = 2.2f, g_maxStretch = 1.7f;
static FILE* g_log; static bool g_raw, g_bones;          // test rig

template <class T> static T& At(const void* p, int o) { return *(T*)((uint8_t*)p + o); }
struct V3 { float x, y, z; };
static V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
static V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
static V3 operator*(V3 a, float k) { return {a.x * k, a.y * k, a.z * k}; }
static float Dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static V3 Cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
static float Len(V3 a) { return sqrtf(Dot(a, a)); }

// ---- who moves how fast -------------------------------------------------------------------------
struct Mover {
    uint8_t* ch; uint8_t* skel;
    V3 pos, vel; double t;                      // measured from the character's position, smoothed
    double paced; float stretch;                              // step length now, 1 = as in the clip
    char clip[40]; float k, rate;
};
static Mover g_m[96];
static double Now() { return *(float*)0x6b044c; }

static Mover* Track(uint8_t* ch) {
    double t = Now(); Mover* m = nullptr; Mover* old = &g_m[0];
    for (auto& a : g_m) { if (a.ch == ch) { m = &a; break; } if (a.t < old->t || !a.ch) old = &a; }
    V3 p = At<V3>(ch, 0x1c);
    if (!m) { m = old; *m = Mover(); m->ch = ch; m->pos = p; m->t = t; m->stretch = 1; return m; }
    float dt = float(t - m->t);
    if (dt < 0 || dt > 0.5f) { m->pos = p; m->t = t; m->vel = {0, 0, 0}; m->stretch = 1; return m; }
    if (dt < 0.004f) return m;
    V3 v = (p - m->pos) * (1 / dt); v.y = 0;
    if (Len(v) > 600) v = m->vel;               // put somewhere else
    float a = 1 - expf(-dt / g_react);
    m->vel = m->vel + (v - m->vel) * a; m->pos = p; m->t = t;
    return m;
}

// ---- pace ----------------------------------------------------------------------------------------
typedef void(__thiscall* AdvanceFn)(uint8_t* ctl, int a, int b);         // (it goes by the clock and uses neither)
static AdvanceFn g_advance;
static const uintptr_t kAdvanceSlot = 0x65f900;

static const char* ClipName(uint8_t* layer) {   // the movement the legs are in, "SWT_Move_F_Fast"
    int id = At<int8_t>(layer, 0x40); uint8_t* table = At<uint8_t*>(layer, 0xb4);
    if (id == -1 || !table) return nullptr;
    char** e = ((char**(__thiscall*)(void*, int))0x443ca0)(table, id);
    return e && e[0] && e[1] && !strcmp(e[0], e[1]) && strstr(e[0], "ove_") ? e[0] : nullptr;     // Move_, CMove_: repeats itself
}
static float Travel(uint8_t* clip) {           // how far the body goes in one round of the clip
    uint8_t* poses = At<uint8_t*>(At<uint8_t*>(clip, 0x24), 0x34);
    if (!poses) return 0;
    V3 d = At<V3>(poses, At<int>(clip, 0x2c) * 0x2c + 0x18) - At<V3>(poses, 0x18);
    d.y = 0; return Len(d);
}
static void Pace(uint8_t* ctl) {
    uint8_t* layer = ctl - 0x80;
    if (!Readable(layer, 0x100)) return;
    uintptr_t vt = At<uintptr_t>(layer, 0);
    if (vt != 0x66ae9c && vt != 0x66aee8 && vt != 0x66af1c) return;
    uint8_t* ch = At<uint8_t*>(layer, 0x2c); uint8_t** player = At<uint8_t**>(ctl, 0x14);
    if (!ch || !player || At<int>(player, 0xc) < 1) return;
    const char* name = ClipName(layer);
    if (!name) return;
    Mover* m = Track(ch);
    m->skel = player[0]; lstrcpynA(m->clip, name, 40);
    uint8_t* clip = *At<uint8_t**>(player, 8);
    if (!clip || At<uintptr_t>(clip, 0) != 0x665a10) return;                                       // (still blending)
    int n = At<int>(clip, 0x2c) - At<int>(clip, 0x28), whole = At<int>(clip, 0x2c); float travel = Travel(clip);
    if (n < 1 || whole < 2 || travel < 8) return;
    float speed = Len(m->vel), k = speed / (travel / (whole * 0.1f));
    m->k = k; m->rate = At<float>(ctl, 0x24);
    if (g_raw) return;
    if (k < 0.4f) k = 0.4f; if (k > 6) k = 6;
    float rate = powf(k, g_share); if (rate > g_maxRate) rate = g_maxRate;
    float want = k / rate; if (want > g_maxStretch) want = g_maxStretch;
    if (speed < 12) { rate = 1; want = 1; }
    float dt = float(Now() - m->paced); m->paced = Now();
    if (dt > 0) m->stretch += (want - m->stretch) * (1 - expf(-(dt < 0.03f ? dt : 0.03f) / 0.08f));       // (after a blend: bit by bit)
    // The pose follows from the clip's start time: move that along, so the legs go on from where they are
    int start = At<int>(clip, 4), end = At<int>(clip, 8), now = (int)(Now() * 1000);
    if (end <= start) { At<float>(ctl, 0x24) = rate; return; }
    float was = n * 100.0f / (end - start);
    if (fabsf(rate / was - 1) > 0.03f && now >= start) {
        start = now - (int)((now - start) * was / rate + 0.5f);
        At<int>(clip, 4) = start; At<int>(clip, 8) = start + (int)(n * 100 / rate + 0.5f);
        At<float>(ctl, 0x24) = rate;
    } else At<float>(ctl, 0x24) = was;          // (the game sets it back when it lines up the next round)
    m->rate = At<float>(ctl, 0x24);
}
static void __fastcall Advance(uint8_t* ctl, void*, int a, int b) {
    if (g_on && At<void*>(ctl, 0x14)) Pace(ctl);
    g_advance(ctl, a, b);
}

// ---- length of the steps ---------------------------------------------------------------------------
struct Mat { V3 r[4]; };                        // a point goes p.x*r[0] + p.y*r[1] + p.z*r[2] + r[3]
static V3 Turned(V3 v, V3 axis, float c, float s) { return v * c + Cross(axis, v) * s + axis * (Dot(axis, v) * (1 - c)); }
// Turns a bone and what hangs on it about a point, from one direction to another
static void Swing(uint8_t* bones, int n, int bone, V3 at, V3 from, V3 to, V3 shift) {
    float l = Len(from) * Len(to); if (l < 1e-4f) return;
    V3 ax = Cross(from, to); float s = Len(ax) / l, c = Dot(from, to) / l;
    ax = s > 1e-5f ? ax * (1 / Len(ax)) : V3{0, 1, 0};
    bool in[128] = {};
    for (int i = bone; i < n && i < 128; i++) {
        int p = At<uint16_t>(bones, i * 0x94 + 0x14);
        if (i != bone && !(p < i && in[p])) continue;
        in[i] = true;
        Mat& m = At<Mat>(bones, i * 0x94 + 0x18);
        for (int r = 0; r < 3; r++) m.r[r] = Turned(m.r[r], ax, c, s);
        m.r[3] = Turned(m.r[3] - at, ax, c, s) + at + shift;
    }
}
struct Legs { int bones, thighL, thighR; };     // calf and foot follow the thigh
static const Legs kLegs[] = {{52, 44, 48}, {37, 29, 33}, {34, 26, 30}, {40, 32, 36}};

static void Stretch(uint8_t* bones, int n, const Legs& g, V3 dir, float k) {
    V3 mid = At<V3>(bones, 0x3c);
    const int thighs[2] = {g.thighL, g.thighR};
    for (int thigh : thighs) {
        V3 hip = At<V3>(bones, thigh * 0x94 + 0x3c), knee = At<V3>(bones, (thigh + 1) * 0x94 + 0x3c), foot = At<V3>(bones, (thigh + 2) * 0x94 + 0x3c);
        Mat keep[2] = {At<Mat>(bones, (thigh + 2) * 0x94 + 0x18), At<Mat>(bones, (thigh + 3) * 0x94 + 0x18)};
        float a = Len(knee - hip), b = Len(foot - knee);
        V3 goal = foot + dir * (Dot(foot - mid, dir) * (k - 1)), d = goal - hip; float l = Len(d), reach = (a + b) * 0.995f;
        if (a < 1 || b < 1 || l < 1) continue;
        if (l > reach) { d = d * (reach / l); l = reach; goal = hip + d; }
        V3 u = d * (1 / l), bend = knee - hip; bend = bend - u * Dot(bend, u);
        float bl = Len(bend); if (bl < 1e-3f) continue;
        float along = (a * a - b * b + l * l) / (2 * l), out = a * a - along * along; out = out > 0 ? sqrtf(out) : 0;
        V3 knee2 = hip + u * along + bend * (out / bl);
        Swing(bones, n, thigh, hip, knee - hip, knee2 - hip, {0, 0, 0});
        V3 foot1 = At<V3>(bones, (thigh + 2) * 0x94 + 0x3c);
        Swing(bones, n, thigh + 1, knee2, foot1 - knee2, goal - knee2, {0, 0, 0});
        for (int i = 0; i < 2; i++) { keep[i].r[3] = keep[i].r[3] + (goal - foot); At<Mat>(bones, (thigh + 2 + i) * 0x94 + 0x18) = keep[i]; }   // the foot keeps its angle
    }
}
// ---- from one movement into the next ------------------------------------------------------------------
// The game starts every clip at its first pose, whichever foot is in front, and after the first round
// halts for a fifth of a second to blend the clip into itself. Here a movement starts at the pose
// closest to how the legs stand, and goes round without the halt.
typedef void(__thiscall* BlendFn)(void* ctl, const char* clip, int pose, float seconds, int prio);
typedef void(__thiscall* PlayFn)(void* ctl, const char* clip, int first, int last, int prio);
static const BlendFn kBlend = (BlendFn)0x474910;
static const PlayFn kPlay = (PlayFn)0x4747f0;
static int g_first; static uint8_t* g_firstCtl;

static bool IsMove(const char* s) { return s && strstr(s, "ove_"); }
static int ClosestPose(uint8_t* ctl, const char* name, float seconds) {
    uint8_t** player = At<uint8_t**>(ctl, 0x14); void* lib = *(void**)0x6c0ddc;
    if (!player || !player[0] || !lib) return 0;
    uint8_t* bones = At<uint8_t*>(player[0], 0x50); int nb = At<int>(player[0], 0x54);
    const Legs* g = nullptr; for (auto& l : kLegs) if (l.bones == nb) g = &l;
    if (!g || !bones) return 0;
    uint32_t id = ((uint32_t(__thiscall*)(void*, const char*, int))0x55a520)(lib, name, 0);
    uint8_t* clip = ((uint8_t*(__thiscall*)(void*, uint32_t))0x55a710)(lib, id);
    if (!clip) return 0;
    int n = ((int(__thiscall*)(void*))0x5686b0)(clip) - 1;       // (the last pose is the first again)
    if (n < 4 || n > 200) return 0;
    int moved = At<uint16_t>(clip, 0x38); const uint16_t* list = ((const uint16_t*(__thiscall*)(void*))0x55a1b0)(clip);
    int at[4], bone[4] = {g->thighL, g->thighL + 1, g->thighR, g->thighR + 1};
    for (int b = 0; b < 4; b++) {
        at[b] = moved ? -1 : bone[b];
        for (int i = 0; i < moved; i++) if (list[i] == bone[b]) at[b] = i;
        if (at[b] < 0) return 0;
    }
    int best = 0; float bestD = 1e9f;
    for (int p = 0; p < n; p++) {
        const float* q = ((const float*(__thiscall*)(void*, int))0x55a0d0)(clip, p); float d = 0;
        for (int b = 0; b < 4; b++) {
            const float *x = q + 4 * at[b], *y = &At<float>(bones, bone[b] * 0x94 + 0x78);
            float c = fabsf(x[0] * y[0] + x[1] * y[1] + x[2] * y[2] + x[3] * y[3]);
            d += 1 - (c < 1 ? c : 1);
        }
        if (d < bestD) { bestD = d; best = p; }
    }
    int to = (best + (int)(seconds * 12 + 0.5f)) % n;               // the legs go on during the blend
    LogV(2, "steps: %s from pose %d (%.3f), blend %.2f s to %d of %d", name, best, bestD, seconds, to, n);
    return to;
}
static void __fastcall StartBlend(uint8_t* ctl, void*, const char* clip, int pose, float seconds, int prio) {
    g_firstCtl = nullptr;
    if (g_on && !g_raw && IsMove(clip)) { g_first = pose = ClosestPose(ctl, clip, seconds); g_firstCtl = ctl; }
    kBlend(ctl, clip, pose, seconds, prio);
}
static void __fastcall StartPlay(uint8_t* ctl, void*, const char* clip, int first, int last, int prio) {
    if (g_firstCtl == ctl && IsMove(clip)) first = g_first;
    g_firstCtl = nullptr;
    kPlay(ctl, clip, first, last, prio);
}
static void __fastcall QueuePlay(uint8_t* ctl, void*, const char* clip, int first, int last, int prio) {     // the next round
    float rate = At<float>(ctl, 0x24);
    kPlay(ctl, clip, first, last, prio);        // (this also shows the present round at the clip's own pace: put right at once)
    if (g_on && !g_raw && IsMove(clip) && rate > 0.1f) { At<float>(ctl, 0x24) = rate; g_advance(ctl, 0, 0); }
}
static void __fastcall LoopBlend(uint8_t* ctl, void*, const char* clip, int pose, float seconds, int prio) {
    if (!g_on || g_raw || !IsMove(clip)) kBlend(ctl, clip, pose, seconds, prio);          // (otherwise straight on)
}

typedef void(__fastcall* PoseFn)(uint8_t* skel);
static PoseFn g_pose = (PoseFn)0x573bb0;
static void __fastcall Pose(uint8_t* skel) {
    g_pose(skel);
    if (!g_on) return;
    double t = Now(); Mover* m = nullptr;
    for (auto& a : g_m) if (a.skel == skel && t - a.t < 0.15 && t >= a.t) { m = &a; break; }
    if (!m) return;
    uint8_t* bones = At<uint8_t*>(skel, 0x50); int n = At<int>(skel, 0x54); float speed = Len(m->vel);
    const Legs* g = nullptr; for (auto& l : kLegs) if (l.bones == n) g = &l;
    if (!g || !bones) return;
    float some = (speed - 8) / 32; if (some > 1) some = 1;        // turning round on the spot: fades out and in again
    float k = 1 + (m->stretch - 1) * some;
    if (!g_raw && some > 0 && fabsf(k - 1) > 0.01f) Stretch(bones, n, *g, m->vel * (1 / speed), k);
    if (g_log) {
        fprintf(g_log, "%.4f %p %s %.1f %.3f %.3f %.3f", t, m->ch, m->clip, speed, m->k, m->rate, m->stretch);
        const int show[6] = {0, g->thighL, g->thighL + 2, g->thighL + 3, g->thighR + 2, g->thighR + 3};
        for (int i : show) { V3 p = At<V3>(bones, i * 0x94 + 0x3c); fprintf(g_log, " %.2f %.2f %.2f", p.x, p.y, p.z); }
        fprintf(g_log, " %.2f %.2f %.2f", m->pos.x, m->pos.y, m->pos.z);
        if (g_bones) for (int i = 0; i < n; i++) { V3 p = At<V3>(bones, i * 0x94 + 0x3c); fprintf(g_log, " %d %.2f %.2f %.2f", At<uint16_t>(bones, i * 0x94 + 0x14), p.x, p.y, p.z); }
        fprintf(g_log, "\n");
    }
}

void Tune(const char* s) {                      // test rig: "loco raw 1", "loco log 1", "loco set <share> <max pace> <max step>"
    if (!strncmp(s, "raw ", 4)) g_raw = atoi(s + 4) != 0;
    else if (!strncmp(s, "bones ", 6)) g_bones = atoi(s + 6) != 0;
    else if (!strncmp(s, "log ", 4)) {
        if (g_log) { fclose(g_log); g_log = nullptr; }
        char path[MAX_PATH]; _snprintf(path, MAX_PATH, "%srig_loco.txt", g_dir);
        if (atoi(s + 4)) g_log = fopen(path, atoi(s + 4) == 2 ? "a" : "w");
    } else sscanf(s, "set %f %f %f %f", &g_share, &g_maxRate, &g_maxStretch, &g_react);
}
void Init() {
    g_on = IniInt("Animation", "MatchSteps", 1);
    if (!g_on) { Log("steps match the speed: off"); return; }         // (the game is left exactly as it was)
    static const uintptr_t calls[2] = {0x5744e6, 0x5773fe};
    bool ok = Readable((void*)kAdvanceSlot, 4) && *(uintptr_t*)kAdvanceSlot == 0x4746e0 && Readable((void*)0x573bb0, 8) && !memcmp((void*)0x4746e0, "\x56\x8b\x71\x14\x85\xf6", 6);
    for (uintptr_t c : calls) ok = ok && Readable((void*)c, 5) && *(uint8_t*)c == 0xe8 && c + 5 + *(int*)(c + 1) == 0x573bb0;
    if (!ok) { Log("steps: this swat.exe build is not recognised - off"); g_on = 0; return; }
    g_advance = (AdvanceFn)0x4746e0;
    void* f = (void*)Advance; WriteCode(kAdvanceSlot, &f, 4);
    for (uintptr_t c : calls) { int rel = (int)((uintptr_t)Pose - (c + 5)); WriteCode(c + 1, &rel, 4); }
    struct { uintptr_t at, was; void* now; } starts[5] = {{0x62551c, 0x474910, (void*)StartBlend}, {0x625551, 0x4747f0, (void*)StartPlay}, {0x6255e6, 0x474910, (void*)LoopBlend},
        {0x625614, 0x4747f0, (void*)QueuePlay}, {0x62540e, 0x4747f0, (void*)QueuePlay}};
    for (auto& s : starts) ok = ok && Readable((void*)s.at, 5) && *(uint8_t*)s.at == 0xe8 && s.at + 5 + *(int*)(s.at + 1) == s.was;
    if (ok) for (auto& s : starts) { int rel = (int)((uintptr_t)s.now - (s.at + 5)); WriteCode(s.at + 1, &rel, 4); }
    else Log("steps: movement changes left as they are");
    Log("steps match the speed: on");
}
}  // namespace loco
