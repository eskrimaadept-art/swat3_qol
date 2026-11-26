// Offline test of the ragdoll physics: a fake SWAT 3 (entity list, skeleton, level made of a
// floor and optional walls) drives rag.cpp exactly as the game would, frame by frame.
// Build and run with tests/run.sh. This is a simulation of the game, not the game.
#include "../src/rag.h"
#include "../src/vmath.h"

// ---------------- tiny C library (32-bit Linux, no libc) ----------------
extern "C" {
static int sys3(int n, int a, int b, int c) { int r; asm volatile("int $0x80" : "=a"(r) : "a"(n), "b"(a), "c"(b), "d"(c) : "memory"); return r; }
void* memcpy(void* d, const void* s, size_t n) { char* a = (char*)d; const char* b = (const char*)s; while (n--) *a++ = *b++; return d; }
void* memmove(void* d, const void* s, size_t n) { char* a = (char*)d; const char* b = (const char*)s; if (a < b) while (n--) *a++ = *b++; else { a += n; b += n; while (n--) *--a = *--b; } return d; }
void* memset(void* d, int c, size_t n) { char* a = (char*)d; while (n--) *a++ = (char)c; return d; }
int memcmp(const void* x, const void* y, size_t n) { const unsigned char *a = (const unsigned char*)x, *b = (const unsigned char*)y; for (; n; n--, a++, b++) if (*a != *b) return *a - *b; return 0; }
size_t strlen(const char* s) { size_t n = 0; while (s[n]) n++; return n; }
static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
int _stricmp(const char* a, const char* b) { while (*a && lower(*a) == lower(*b)) { a++; b++; } return lower(*a) - lower(*b); }
static char g_heap[16 << 20]; static size_t g_heapTop;
void* malloc(size_t n) { n = (n + 15) & ~15u; if (g_heapTop + n > sizeof(g_heap)) return 0; void* p = g_heap + g_heapTop; g_heapTop += n; return p; }
void* calloc(size_t n, size_t s) { void* p = malloc(n * s); if (p) memset(p, 0, n * s); return p; }
void free(void*) {}
double sin(double x) { double r; asm("fsin" : "=t"(r) : "0"(x)); return r; }
double cos(double x) { double r; asm("fcos" : "=t"(r) : "0"(x)); return r; }
double atan2(double y, double x) { double r; asm("fpatan" : "=t"(r) : "0"(x), "u"(y) : "st(1)"); return r; }
static double fsqrt(double x) { double r; asm("fsqrt" : "=t"(r) : "0"(x)); return r; }
double acos(double x) { return atan2(fsqrt(1 - x * x), x); }
double floor(double x) { long long t = (long long)x; if ((double)t > x) t--; return (double)t; }
double ceil(double x) { long long t = (long long)x; if ((double)t < x) t++; return (double)t; }
static double fln(double x) { double r; asm("fldln2\n fxch\n fyl2x" : "=t"(r) : "0"(x)); return r; }
static double fexp(double x) {
    int k = (int)(x / 0.6931471805599453); if (x < 0) k--;
    double r = x - k * 0.6931471805599453, term = 1, sum = 1;
    for (int i = 1; i < 25; i++) { term *= r / i; sum += term; }
    while (k > 0) { sum *= 2; k--; }
    while (k < 0) { sum *= 0.5; k++; }
    return sum;
}
double pow(double a, double b) { return a <= 0 ? 0 : fexp(b * fln(a)); }
int __cxa_atexit(void (*)(void*), void*, void*) { return 0; }
void* __dso_handle;
}
static int strcmp_(const char* a, const char* b) { while (*a && *a == *b) { a++; b++; } return *a - *b; }
static void Out(const char* s, int n) { sys3(4, 1, (int)s, n); }
static int Fmt(char* o, int cap, const char* f, va_list a) {
    int n = 0;
    auto put = [&](char c) { if (n < cap - 1) o[n] = c; n++; };
    for (; *f; f++) {
        if (*f != '%') { put(*f); continue; }
        f++;
        int prec = 6;
        if (*f == '.') { f++; prec = 0; while (*f >= '0' && *f <= '9') prec = prec * 10 + (*f++ - '0'); }
        if (*f == 'd') { int v = va_arg(a, int); char t[16]; int k = 0; unsigned u = v < 0 ? -v : v; do t[k++] = '0' + u % 10; while (u /= 10); if (v < 0) put('-'); while (k) put(t[--k]); }
        else if (*f == 's') { const char* s = va_arg(a, const char*); while (*s) put(*s++); }
        else if (*f == 'p') { unsigned v = va_arg(a, unsigned); for (int i = 7; i >= 0; i--) put("0123456789abcdef"[(v >> (i * 4)) & 15]); }
        else if (*f == 'f' || *f == 'g') {
            double v = va_arg(a, double);
            if (v < 0) { put('-'); v = -v; }
            double r = 0.5; for (int i = 0; i < prec; i++) r /= 10; v += r;
            unsigned ip = (unsigned)v; double fp = v - ip;
            char t[24]; int k = 0; do t[k++] = '0' + ip % 10; while (ip /= 10); while (k) put(t[--k]);
            if (prec) { put('.'); for (int i = 0; i < prec; i++) { fp *= 10; int d = (int)fp; put('0' + d); fp -= d; } }
        } else put(*f);
    }
    if (n < cap) o[n] = 0; else o[cap - 1] = 0;
    return n;
}
static void Print(const char* f, ...) { char b[512]; va_list a; va_start(a, f); int n = Fmt(b, 512, f, a); va_end(a); Out(b, n < 511 ? n : 511); }

// ---------------- what main.cpp would provide ----------------
RagConfig g_rc;
char g_dir[MAX_PATH];
uintptr_t g_fnIsClass, g_fnFk, g_fnTrace;
static int g_logLines;
void Log(const char* fmt, ...) { char b[512]; va_list a; va_start(a, fmt); int n = Fmt(b, 510, fmt, a); va_end(a); if (n > 509) n = 509; b[n++] = '\n'; Out("  log: ", 7); Out(b, n); g_logLines++; }
static uint8_t* g_engineAddr;
uintptr_t TestAddr(const char* env, uintptr_t def) {
    if (!_stricmp(env, "RAG_TEST_ENGINE")) return (uintptr_t)g_engineAddr;
    return def;
}

// ---------------- Windows bits ----------------
static double g_time;   // seconds
extern "C" int IsBadReadPtr(const void* p, size_t) { return p == 0; }
extern "C" DWORD GetTickCount() { return 100000 + (DWORD)(g_time * 1000); }
extern "C" BOOL QueryPerformanceCounter(LARGE_INTEGER* c) { c->QuadPart = (long long)(g_time * 1e6) + 1000000000LL; return 1; }
extern "C" BOOL QueryPerformanceFrequency(LARGE_INTEGER* f) { f->QuadPart = 1000000; return 1; }

// ---------------- fake game ----------------
struct FakeBone { char name[20]; uint16_t parent; uint16_t region; Xf world; Xf local; uint8_t pad[0x94 - 0x78]; };
static_assert(sizeof(FakeBone) == 0x94, "bone record");
static uint8_t g_engine[0x500], g_session[0x8100], g_wrapper[0x40], g_char[0xe00], g_model[0x40], g_skel[0xa0], g_skin[0xc0];
static uint8_t* g_skelTable[4];
static FakeBone g_bones[37];
static int g_nb = 37;

static Xf RootB() { Xf r = *(Xf*)(g_skel + 0x58); r.r[0] = -r.r[0]; return r; }
static void __attribute__((thiscall)) FakeFk(void* skel) {
    for (int i = 0; i < g_nb; i++) {
        Xf par = g_bones[i].parent == 0xffff ? RootB() : g_bones[g_bones[i].parent].world;
        g_bones[i].world = XMul(g_bones[i].local, par);
    }
    *(int*)((uint8_t*)skel + 0x88) = 0;
}
static int __attribute__((thiscall)) FakeIsClass(void*, const char*) { return 1; }

// level: floor y = 0, optional wall plane, optional box (a step / table)
static bool g_noFloor;
static bool g_wall; static float g_wallZ = -12;
static bool g_box; static V3 g_boxMin, g_boxMax;
static int g_traces;
static bool SegPlane(const V3& a, const V3& b, const V3& n, float d, float* t) {   // plane n.p = d, solid side n.p < d
    float da = Dot(n, a) - d, db = Dot(n, b) - d;
    if (da < 0 || db >= 0) return false;
    *t = da / (da - db);
    return true;
}
static void __attribute__((cdecl)) FakeTrace(float* res, float* from, float* to, void*, int, int) {
    g_traces++;
    V3 a(from[0], from[1], from[2]), b(to[0], to[1], to[2]);
    float best = 2; V3 bn;
    float t;
    if (SegPlane(a, b, V3(0, 1, 0), 0, &t) && t < best) { best = t; bn = V3(0, 1, 0); }
    if (g_wall && SegPlane(a, b, V3(0, 0, 1), g_wallZ, &t) && t < best) { best = t; bn = V3(0, 0, 1); }
    if (g_box) {   // only the top and the front face (z = max)
        if (SegPlane(a, b, V3(0, 1, 0), g_boxMax.y, &t)) { V3 p = a + (b - a) * t; if (p.x > g_boxMin.x && p.x < g_boxMax.x && p.z > g_boxMin.z && p.z < g_boxMax.z && t < best) { best = t; bn = V3(0, 1, 0); } }
        if (SegPlane(a, b, V3(0, 0, 1), g_boxMax.z, &t)) { V3 p = a + (b - a) * t; if (p.x > g_boxMin.x && p.x < g_boxMax.x && p.y < g_boxMax.y && t < best) { best = t; bn = V3(0, 0, 1); } }
    }
    if (best > 1 || g_noFloor) return;
    V3 p = a + (b - a) * best;
    res[0] = p.x; res[1] = p.y; res[2] = p.z; res[4] = Len(b - a) * best;
    res[7] = bn.x; res[8] = bn.y; res[9] = bn.z;
    *(uint32_t*)&res[10] = 0;
}

// A standing person facing +z, its left at +x. Bone x axis along the bone; knees bend
// towards -y of the thigh (y = forward on legs), elbows towards -y of the upper arm (y = back).
struct BoneDef { const char* name; int parent; V3 pos; V3 yHint; };
static BoneDef kDefs[37] = {
    {"Biped Pelvis", -1, {0, 39, 0}, {0, 0, 1}},
    {"Biped Spine", 0, {0, 41.8f, 0}, {0, 0, 1}},
    {"Biped Spine1", 1, {0, 46.8f, 0}, {0, 0, 1}},
    {"Biped Spine2", 2, {0, 53, 0}, {0, 0, 1}},
    {"Biped Neck", 3, {0, 61.1f, 0}, {0, 0, 1}},
    {"Biped Head", 4, {0, 65.3f, 0}, {0, 0, 1}},
    {"Biped Ponytail1", 5, {0, 68, -2.7f}, {0, 0, 1}},
    {"Biped Ponytail11", 6, {0, 65, -4}, {0, 0, 1}},
    {"Biped Ponytail12", 7, {0, 61, -4.5f}, {0, 0, 1}},
    {"Biped L Clavicle", 4, {1.5f, 61.1f, 0}, {0, 0, 1}},
    {"Biped L UpperArm", 9, {7.2f, 60.5f, 0}, {0, 0, -1}},
    {"Biped L Forearm", 10, {7.6f, 48, 0}, {0, 0, -1}},
    {"Biped L Hand", 11, {7.8f, 37.2f, 0.5f}, {0, 0, -1}},
    {"Biped L Finger0", 12, {7.8f, 35.4f, 1.8f}, {0, 0, -1}},
    {"Biped L Finger01", 13, {7.8f, 33.8f, 2}, {0, 0, -1}},
    {"Biped L Finger1", 12, {7.8f, 33.7f, 0.8f}, {0, 0, -1}},
    {"Biped L Finger11", 15, {7.8f, 30.8f, 0.8f}, {0, 0, -1}},
    {"Biped L Finger2", 12, {7.8f, 33.7f, -0.2f}, {0, 0, -1}},
    {"Biped L Finger21", 17, {7.8f, 31.2f, -0.2f}, {0, 0, -1}},
    {"Biped R Clavicle", 4, {-1.5f, 61.1f, 0}, {0, 0, 1}},
    {"Biped R UpperArm", 19, {-7.2f, 60.5f, 0}, {0, 0, -1}},
    {"Biped R Forearm", 20, {-7.6f, 48, 0}, {0, 0, -1}},
    {"Biped R Hand", 21, {-7.8f, 37.2f, 0.5f}, {0, 0, -1}},
    {"Biped R Finger0", 22, {-7.8f, 35.4f, 1.8f}, {0, 0, -1}},
    {"Biped R Finger01", 23, {-7.8f, 33.8f, 2}, {0, 0, -1}},
    {"Biped R Finger1", 22, {-7.8f, 33.7f, 0.8f}, {0, 0, -1}},
    {"Biped R Finger11", 25, {-7.8f, 30.8f, 0.8f}, {0, 0, -1}},
    {"Biped R Finger2", 22, {-7.8f, 33.7f, -0.2f}, {0, 0, -1}},
    {"Biped R Finger21", 27, {-7.8f, 31.2f, -0.2f}, {0, 0, -1}},
    {"Biped L Thigh", 0, {3.6f, 39, 0}, {0, 0, 1}},
    {"Biped L Calf", 29, {3.6f, 19.9f, 0.6f}, {0, 0, 1}},
    {"Biped L Foot", 30, {3.6f, 4.8f, 0}, {0, 0, 1}},
    {"Biped L Toe0", 31, {3.6f, 0.3f, 3.4f}, {0, 0, 1}},
    {"Biped R Thigh", 0, {-3.6f, 39, 0}, {0, 0, 1}},
    {"Biped R Calf", 33, {-3.6f, 19.9f, 0.6f}, {0, 0, 1}},
    {"Biped R Foot", 34, {-3.6f, 4.8f, 0}, {0, 0, 1}},
    {"Biped R Toe0", 35, {-3.6f, 0.3f, 3.4f}, {0, 0, 1}},
};

// Build the skeleton standing at `base`, turned by `yaw` and tipped forward by `tip` (radians) about the feet
static void BuildPose(V3 base, float yaw, float tip, float lieHeight) {
    Q q = Mul(AxisAngle(V3(0, 1, 0), yaw), AxisAngle(V3(1, 0, 0), tip));
    for (int i = 0; i < 37; i++) {
        const BoneDef& d = kDefs[i];
        // x along the bone: to the first child, else the parent's direction
        int child = -1;
        for (int j = i + 1; j < 37; j++) if (kDefs[j].parent == i) { child = j; break; }
        if (i == 0) child = 1;
        V3 x = child >= 0 ? Norm(kDefs[child].pos - d.pos) : V3(0, 0, 0);
        if (child < 0) { int p = d.parent; int c2 = -1; for (int j = p + 1; j < 37; j++) if (kDefs[j].parent == p) { c2 = j; break; } x = Norm(kDefs[c2].pos - kDefs[p].pos); }
        if (!strcmp_(d.name, "Biped L Foot") || !strcmp_(d.name, "Biped R Foot")) x = V3(0, -1, 0);
        V3 y = Norm(d.yHint - x * Dot(d.yHint, x), V3(0, 1, 0));
        V3 z = Cross(x, y);
        Xf w; w.r[0] = Rot(q, x); w.r[1] = Rot(q, y); w.r[2] = Rot(q, z);
        V3 pos = d.pos;
        if (lieHeight > 0) { pos = V3(pos.x, lieHeight + pos.z * 0.2f, -pos.y); w.r[0] = V3(x.x, x.z, -x.y); w.r[1] = V3(y.x, y.z, -y.y); w.r[2] = V3(z.x, z.z, -z.y); }
        w.t = base + Rot(q, pos);
        g_bones[i].world = w;
        g_bones[i].parent = d.parent < 0 ? 0xffff : d.parent;
        memset(g_bones[i].name, 0, 20);
        memcpy(g_bones[i].name, d.name, strlen(d.name));
    }
    Xf root; root.r[0] = V3(1, 0, 0); root.r[1] = V3(0, 1, 0); root.r[2] = V3(0, 0, 1); root.t = base;
    *(Xf*)(g_skel + 0x58) = root;
    for (int i = 0; i < 37; i++) {
        Xf par = g_bones[i].parent == 0xffff ? RootB() : g_bones[g_bones[i].parent].world;
        Xf inv; XInverse(par, &inv);
        g_bones[i].local = XMul(g_bones[i].world, inv);
    }
}

static void Setup() {
    memset(g_engine, 0, sizeof g_engine);
    g_engineAddr = g_engine;
    *(uint8_t**)(g_engine + 0x4d8) = g_session;
    *(uint8_t***)(g_engine + 0x1b0) = g_skelTable;
    *(int*)(g_session + 0x8040) = 1;
    *(uint8_t**)(g_session + 0x4040) = g_wrapper;
    memcpy(g_wrapper + 0x12, "test_suspect", 13);
    *(uint8_t**)(g_wrapper + 0x34) = g_char;
    *(uint8_t**)(g_char + 0x2dc) = g_model;
    *(int*)(g_model + 0x2c) = 0;
    *(uint32_t*)(g_model + 0x20) = 2;
    g_skelTable[2] = g_skel;
    *(FakeBone**)(g_skel + 0x50) = g_bones;
    *(int*)(g_skel + 0x54) = g_nb;
    *(uint8_t**)(g_skin + 0x78) = g_skel;
    g_fnIsClass = (uintptr_t)&FakeIsClass; g_fnFk = (uintptr_t)&FakeFk; g_fnTrace = (uintptr_t)&FakeTrace;
}

static int g_fd;
static void Dump() {   // every bone's world position this frame
    float buf[37 * 3];
    for (int i = 0; i < 37; i++) { buf[i * 3] = g_bones[i].world.t.x; buf[i * 3 + 1] = g_bones[i].world.t.y; buf[i * 3 + 2] = g_bones[i].world.t.z; }
    sys3(4, g_fd, (int)buf, sizeof buf);
}

static void Frame(float dt) {
    g_time += dt;
    RagOnSkin(g_skin);          // the hook runs first...
    if (*(int*)(g_skel + 0x88)) FakeFk(g_skel);   // ...then the game rebuilds the bones and the mesh
    Dump();
}
static void Shoot(V3 from, V3 to, V3 woundOffset) {
    float bullet[6] = {from.x, from.y, from.z, to.x, to.y, to.z};
    uint32_t args[5] = {(uint32_t)(uintptr_t)g_char, 0, 0, 0, 0};
    memcpy(&args[2], &woundOffset, 12);
    RagOnHit(bullet, args);
}

void HarnessPrint(const char* st, float a, float b) { Print("   twist jump in %s: %.0f -> %.0f\n", st, a, b); }
void RagDebugPoints(void (*)(int, float, float, int, float));
static float HeadTwist() {   // how far the head has turned on the neck since the start (degrees),
    static V3 x0, y0; static bool have;   // not counting nodding or tilting
    Xf l = g_bones[5].local;
    V3 x = Norm(l.r[0]), y = Norm(l.r[1]);
    if (!have) { x0 = x; y0 = y; have = true; return 0; }
    V3 ref = Rot(Swing(x0, x), y0);
    float d = Dot(Norm(ref - x * Dot(ref, x)), Norm(y - x * Dot(y, x)));
    d = d > 1 ? 1 : d < -1 ? -1 : d;
    return (float)acos(d) * 57.29578f;
}
static float MinBoneY() { float m = 1e9f; for (int i = 0; i < 37; i++) if (g_bones[i].world.t.y < m) m = g_bones[i].world.t.y; return m; }
static int g_worstBone, g_worstBoneEver; static float g_worstEver;
static float Stretch() {   // worst change of a bone's distance to its parent (should stay ~0)
    static float rest[37]; static bool have;
    float worst = 0;
    for (int i = 1; i < 37; i++) {
        float l = Len(g_bones[i].world.t - g_bones[g_bones[i].parent].world.t);
        if (!have) rest[i] = l; else { float e = l - rest[i]; if (e < 0) e = -e; if (e > worst) { worst = e; g_worstBone = i; } }
    }
    have = true;
    return worst;
}

extern "C" int main(int argc, char** argv) {
    if (pow(0.4, 0.25) < 0.79 || pow(0.4, 0.25) > 0.80 || pow(2, 10) < 1023.9 || pow(2, 10) > 1024.1) { Print("pow is wrong\n"); return 1; }
    if (acos(0.5) < 1.047 || acos(0.5) > 1.048 || sin(1) < 0.841 || sin(1) > 0.842 || atan2(1, -1) < 2.356 || atan2(1, -1) > 2.357) { Print("trig is wrong\n"); return 1; }
    int scenario = argc > 1 ? argv[1][0] - '0' : 0;
    extern int g_dbgOff;
    if (argc > 3) { g_dbgOff = 0; for (const char* c = argv[3]; *c; c++) g_dbgOff = g_dbgOff * 10 + (*c - '0'); }
    const char* out = argc > 2 ? argv[2] : "frames.bin";
    g_fd = sys3(5, (int)out, 01 | 0100 | 01000, 0644);
    Setup();
    float tip = 0.08f;
    if (scenario == 2) { g_wall = true; tip = -0.1f; }
    if (scenario == 5) { g_noFloor = true; g_rc.gravity = 0; }
    if (scenario == 6) g_rc.friction = 0;
    if (scenario == 7) g_rc.friction = 1;
    if (scenario == 3) { g_box = true; g_boxMin = V3(-20, 0, 6); g_boxMax = V3(20, 18, 30); tip = 0.15f; }
    BuildPose(V3(0, 0, 0), 0.3f, tip, scenario == 4 ? 6.0f : 0);
    Stretch();
    *(uint8_t*)(g_char + 0xdf0) = 4;    // dies now
    *(int*)(g_skel + 0x88) = 1;
    Print("scenario %d\n", scenario);
    float worst = 0, lowest = 1e9f, twist = 0, glide = 0;
    HeadTwist();
    int nFrames = scenario == 8 ? 165 * 14 : 60 * 14;
    for (int f = 0; f < nFrames; f++) {
        if (scenario == 1 && f == 10) Shoot(V3(0, 52, 200), V3(0, 52, -200), V3(0, 52, 0));
        if (scenario == 5 && (f == 25 || f == 40 || f == 60)) Shoot(V3(30, 40 + f * 0.3f, 200), V3(-30, 50, -200), V3(0, 50, 0));
        if (scenario == 4 && f == 120) Shoot(V3(-100, 30, -30), V3(100, 0, -30), V3(0, 6, -30));
        Frame(scenario == 8 ? 1.0f / 165 : scenario == 9 ? 1.0f / 30 : (f % 3 == 0 ? 0.020f : 0.0155f));
        float s = Stretch(); if (s > worst) { worst = s; g_worstBoneEver = g_worstBone; }
        if (argc > 4 && argv[4][0] == 's' && s > 2) Print("f %d stretch %.1f bone %s\n", f, s, kDefs[g_worstBone].name);
        {
            static V3 pp[37]; float e = 0;
            for (int i = 0; i < 37; i++) { V3 v = (g_bones[i].world.t - pp[i]) * 60.0f; if (f > 0) e += Dot(v, v); pp[i] = g_bones[i].world.t; }
            if (argc > 4 && argv[4][0] == 'e' && f % 20 == 0) Print("f %d energy %.0f stretch %.2f\n", f, e, s);
        }
        if (argc > 6 && argv[4][0] == 'q') {
            int f0 = 0, f1 = 0;
            for (const char* c = argv[5]; *c; c++) f0 = f0 * 10 + *c - '0';
            for (const char* c = argv[6]; *c; c++) f1 = f1 * 10 + *c - '0';
            if (f >= f0 && f <= f1) {
                Print("f %d\n", f);
                RagDebugPoints([](int i, float y, float vy, int c, float d) { Print("   pt %d y %.2f vy %.1f n %d d %.2f\n", i, y, vy, c, d); });
            }
        }
        {   // feet sliding along the floor while the body is still on its feet (should stay small)
            static V3 la, ra; V3 nl = g_bones[31].world.t, nr = g_bones[35].world.t;
            if (f > 18 && f < 62) {
                V3 dl = nl - la, dr = nr - ra; dl.y = 0; dr.y = 0;
                if (nl.y < 6) glide += Len(dl); if (nr.y < 6) glide += Len(dr);
            }
            la = nl; ra = nr;
        }
        { float t = HeadTwist(); if (t > twist) twist = t; if (argc > 4 && argv[4][0] == 't' && f % 4 == 0 && f < 160) { extern float g_dbgTwist; Print("f %d head turn %.0f (inside %.0f)\n", f, t, g_dbgTwist); } }
        float m = MinBoneY(); if (m < lowest) lowest = m;
    }
    Print("worst stretched bone %s (frame), ", kDefs[g_worstBoneEver].name);
    Print("worst bone stretch %.3f, lowest bone %.2f, most head turn %.0f degrees, feet moved on the floor %.0f, traces %d\n", worst, lowest, twist, glide, g_traces);
    sys3(6, g_fd, 0, 0);
    return 0;
}
extern "C" __attribute__((naked, noreturn)) void _start() {
    asm("mov (%esp), %eax\n lea 4(%esp), %ecx\n and $-16, %esp\n sub $8, %esp\n push %ecx\n push %eax\n call main\n mov %eax, %ebx\n mov $1, %eax\n int $0x80\n");
}
