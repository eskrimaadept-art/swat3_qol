// The ragdoll itself. A dead body is turned into 23 points (joints) that move under gravity:
//   - the hips and the chest are each a rigid piece joined by a spine that bends a little, and the
//     head is a rigid piece too; kept rigid by "shape matching" (best fit of their starting shape)
//   - arms and legs are chains of fixed-length segments
//   - joints only bend as far as a person's can: hips and shoulders within a range around the
//     body, knees and elbows one way only, ankles, wrists and the neck within a cone
//   - limbs and torso push each other apart, and every point is stopped by the level (the
//     game's own collision trace)
// Each frame the bone matrices are rebuilt from the points and handed to the game, which then
// draws the body in that pose.
#include "rag.h"
#include "vmath.h"

#ifdef RAG_HARNESS
float g_dbgTwist;
void HarnessPrint(const char*, float, float);
int g_dbgOff;   // test switches: 1 = no joint limits, 2 = no self collision, 4 = no level, 8 = no shape matching
#define DBG_OFF(bit) (g_dbgOff & (bit))
#else
#define DBG_OFF(bit) 0
#endif

namespace {

// ---- skeleton layout (3ds Max Biped, as SWAT 3 uses it) -----------------------------------
enum Bn { B_PELVIS, B_SPINE, B_SPINE1, B_SPINE2, B_NECK, B_HEAD, B_LCLAV, B_LUARM, B_LFARM, B_LHAND, B_RCLAV, B_RUARM,
          B_RFARM, B_RHAND, B_LTHIGH, B_LCALF, B_LFOOT, B_LTOE, B_RTHIGH, B_RCALF, B_RFOOT, B_RTOE, B_COUNT };
const char* const kBoneNames[B_COUNT] = {
    "Biped Pelvis", "Biped Spine", "Biped Spine1", "Biped Spine2", "Biped Neck", "Biped Head",
    "Biped L Clavicle", "Biped L UpperArm", "Biped L Forearm", "Biped L Hand",
    "Biped R Clavicle", "Biped R UpperArm", "Biped R Forearm", "Biped R Hand",
    "Biped L Thigh", "Biped L Calf", "Biped L Foot", "Biped L Toe0",
    "Biped R Thigh", "Biped R Calf", "Biped R Foot", "Biped R Toe0"};
const int kTorsoBones[] = {B_PELVIS, B_SPINE, B_SPINE1, B_SPINE2, B_NECK, B_LCLAV, B_RCLAV};
const int kLowerBones[] = {B_PELVIS, B_SPINE};                                   // move with the hips
const int kUpperBones[] = {B_SPINE1, B_SPINE2, B_NECK, B_LCLAV, B_RCLAV};          // move with the chest

// points
enum Pt { P_PELVIS, P_SPINE1, P_CHEST, P_NECK, P_HEAD, P_HTOP, P_HSIDE,
          P_LSH, P_LEL, P_LWR, P_LTIP, P_RSH, P_REL, P_RWR, P_RTIP,
          P_LHIP, P_LKN, P_LAN, P_LTOE, P_RHIP, P_RKN, P_RAN, P_RTOE, NP };
const float kMass[NP] = {12, 8, 10, 3, 4, 1.5f, 1.5f, 3, 2, 1.2f, 0.5f, 3, 2, 1.2f, 0.5f, 4, 5, 2.5f, 0.8f, 4, 5, 2.5f, 0.8f};
const float kSelfR[NP] = {6, 6, 6.5f, 3.5f, 4.5f, 3.5f, 3, 3.5f, 2.5f, 2, 1.8f, 3.5f, 2.5f, 2, 1.8f, 4, 3.5f, 2.5f, 2, 4, 3.5f, 2.5f, 2};
const float kWorldR[NP] = {5, 4.5f, 5, 3, 4.5f, 2.5f, 1, 3, 2, 1.8f, 1.2f, 3, 2, 1.8f, 1.2f, 4, 2.5f, 2, 1.2f, 4, 2.5f, 2, 1.2f};
const int kGroup[NP] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 0, 2, 2, 2, 0, 3, 3, 3, 0, 4, 4, 4};
const int kLowerPts[4] = {P_PELVIS, P_SPINE1, P_LHIP, P_RHIP};
const int kUpperPts[5] = {P_SPINE1, P_CHEST, P_NECK, P_LSH, P_RSH};
const int kHeadPts[4] = {P_NECK, P_HEAD, P_HTOP, P_HSIDE};

// limb chains: root point (on the torso) and three more; the bone moved by each segment
struct Chain { int pt[4]; int bone[3]; bool arm; bool left; };
const Chain kChains[4] = {
    {{P_LSH, P_LEL, P_LWR, P_LTIP}, {B_LUARM, B_LFARM, B_LHAND}, true, true},
    {{P_RSH, P_REL, P_RWR, P_RTIP}, {B_RUARM, B_RFARM, B_RHAND}, true, false},
    {{P_LHIP, P_LKN, P_LAN, P_LTOE}, {B_LTHIGH, B_LCALF, B_LFOOT}, false, true},
    {{P_RHIP, P_RKN, P_RAN, P_RTOE}, {B_RTHIGH, B_RCALF, B_RFOOT}, false, false},
};
const float kPi = 3.14159265f, kDeg = kPi / 180;
const float kLimitK = 0.5f;   // share of a joint-limit correction done per pass (softer = no jitter)

// joint ranges, degrees, measured from "straight down along the body":
//                      forward, outward, backward, across the body
const float kHipRange[4] = {115, 55, 25, 25};
const float kShoulderRange[4] = {175, 175, 55, 110};
const float kKneeMax = 150, kElbowMax = 150, kAnkleCone = 35, kWristCone = 75, kNeckCone = 55, kNeckTwist = 45;

enum State { S_WAIT, S_SIM, S_REST, S_LYING, S_OFF };

struct Cluster {
    int n; const int* idx;
    V3 rest[8];        // starting shape, relative to its centre of mass
    V3 com0, com;      // centre of mass at the start / now
    Q q;               // rotation since the start
};

struct Body {
    uint8_t* skel; uint8_t* chr; char name[33];
    int state;
    DWORD t0, tLying, lastHitTick;
    LARGE_INTEGER lastQpc;
    bool seen;
    // skeleton
    int nb; uint8_t* bones;
    int bi[B_COUNT];
    int parent[64];
    int role[64];                  // 0 = left to the game, 1 = hips, 2 = head, 3 = limb segment, 4 = chest
    Xf world0[64], local0[64];
    // points
    V3 p[NP], v[NP], p0[NP];
    V3 lastP[NP]; bool lastValid; double lastT;
    float invM[NP];
    float segLen[4][3];
    Cluster torso, upper, head;    // torso = the hips piece, upper = the chest piece
    Q qBone[B_COUNT];              // rotation of each moved bone since the start
    // the body's own directions at the start: up, its left, its front
    V3 up0, left0, front0;
    float limbExtra[4];            // hip / shoulder range widened when the start pose is outside it
    V3 bend0[4];                   // knee / elbow bend direction at the start
    float neckExtra;
    float minDist[NP][NP];         // self collision: how close two points may get (less if they started closer)
    bool contact[NP];
    V3 planeN[NP]; float planeD[NP];   // surface a point rests against: n.p >= d
    float planeFull[NP];               // where d is heading (surface + the point's radius)
    float simTime, stillTime;
    // dying stumble: for a moment the body tries to stay up and steps to catch itself
    float muscleTime;              // how long the muscles last (0 = none)
    float legLen0[2];              // hip to ankle at the start (standing legs)
    int stepFoot; float stepT, stepDur, stepLift; V3 stepFrom, stepTo; int steps;
    bool planted[2]; V3 plantAnkle[2], plantToe[2];   // a foot standing on the floor stays where it is
    V3 snap[NP]; float snapTime; int stillCount;   // resting test: compare with a quarter second ago
    V3 startPelvis; float startHips;
};

const int kMaxBodies = 48;
Body* g_bodies[kMaxBodies];
int g_nBodies;
DWORD g_lastScan;
bool g_loggedSkeleton, g_loggedFront;

struct Hit { uint8_t* chr; DWORD tick; V3 pos, from, dir; };
Hit g_hits[32];
int g_hitHead, g_hitCount;
int g_hitLogs;

double Now() {
    static LARGE_INTEGER f; if (!f.QuadPart) QueryPerformanceFrequency(&f);
    LARGE_INTEGER c; QueryPerformanceCounter(&c);
    return (double)c.QuadPart / (double)f.QuadPart;
}

// ---- game access --------------------------------------------------------------------------
uint8_t* Engine() {
    static uintptr_t test = TestAddr("RAG_TEST_ENGINE", 0);
    if (test) return (uint8_t*)test;
    return Readable((void*)0x6c0ddc, 4) ? *(uint8_t**)0x6c0ddc : nullptr;
}
bool IsChar(uint8_t* c) {
    typedef int(__thiscall * Fn)(void*, const char*);
    return ((Fn)g_fnIsClass)(c, "Char") != 0;
}
void RunFk(uint8_t* skel) {
    typedef void(__thiscall * Fn)(void*);
    ((Fn)g_fnFk)(skel);
}
// Level collision between two points. Characters are ignored (the trace may hit other bodies).
bool Trace(Body* b, const V3& from, const V3& to, V3* hit, V3* normal) {
    float res[20] = {};
    res[4] = 1e8f;
    float f[3] = {from.x, from.y, from.z}, t[3] = {to.x, to.y, to.z};
    typedef void(__cdecl * Fn)(float*, float*, float*, void*, int, int);
    ((Fn)g_fnTrace)(res, f, t, b->chr, 0x21009a, 1);
    if (!(res[4] < 1e8f)) return false;
    uint8_t* ent = *(uint8_t**)&res[10];
    if (ent && Readable(ent, 0x40) && Readable(*(void**)ent, 8) && IsChar(ent)) return false;
    *hit = V3(res[0], res[1], res[2]);
    V3 n(res[7], res[8], res[9]);
    V3 d = to - from;
    if (Len(n) < 0.5f) n = Norm(-d, V3(0, 1, 0));
    else n = Norm(n);
    if (Dot(n, d) > 0) n = -n;    // facing the way we came from
    *normal = n;
    return true;
}
float FloorBelow(Body* b, const V3& p) {
    V3 h, n;
    if (Trace(b, p + V3(0, 2, 0), p - V3(0, 300, 0), &h, &n)) return p.y - h.y;
    return 999;
}

inline uint8_t* BoneRec(Body* b, int i) { return b->bones + i * 0x94; }
inline Xf ReadXf(const uint8_t* at) { Xf m; memcpy(&m, at, sizeof(Xf)); return m; }
Xf RootB(Body* b) {   // what the pelvis hangs from: a mirror in x, then the character's root matrix
    Xf root = ReadXf(b->skel + 0x58);
    Xf m = root;
    m.r[0] = -root.r[0];
    return m;
}

// ---- body setup ---------------------------------------------------------------------------
bool Prepare(Body* b) {
    int nb = *(int*)(b->skel + 0x54);
    uint8_t* bones = *(uint8_t**)(b->skel + 0x50);
    if (nb < 1 || nb > 64 || !Readable(bones, nb * 0x94)) {
        Log("'%s': unusual skeleton (%d bones) - left to the game", b->name, nb);
        return false;
    }
    b->nb = nb; b->bones = bones;
    for (int k = 0; k < B_COUNT; k++) {
        b->bi[k] = -1;
        for (int i = 0; i < nb; i++) {
            char nm[21]; memcpy(nm, BoneRec(b, i), 20); nm[20] = 0;
            if (!_stricmp(nm, kBoneNames[k])) { b->bi[k] = i; break; }
        }
        if (b->bi[k] < 0) { Log("'%s': no bone '%s' - left to the game", b->name, kBoneNames[k]); return false; }
    }
    for (int i = 0; i < nb; i++) {
        int par = *(uint16_t*)(BoneRec(b, i) + 0x14);
        b->parent[i] = par == 0xffff ? -1 : par;
        if (par != 0xffff && par >= i) { Log("'%s': unexpected bone order - left to the game", b->name); return false; }
        b->role[i] = 0;
    }
    if (b->parent[b->bi[B_PELVIS]] != -1) { Log("'%s': unexpected bone order - left to the game", b->name); return false; }
    for (int k : kLowerBones) b->role[b->bi[k]] = 1;
    for (int k : kUpperBones) b->role[b->bi[k]] = 4;
    b->role[b->bi[B_HEAD]] = 2;
    for (auto& c : kChains) for (int k = 0; k < 3; k++) b->role[b->bi[c.bone[k]]] = 3;
    if (!g_loggedSkeleton) { g_loggedSkeleton = true; Log("skeleton: %d bones", nb); }
    return true;
}

void PointsFromWorld(Body* b, const Xf* w, V3* p) {
    auto W = [&](int k) -> const Xf& { return w[b->bi[k]]; };
    p[P_PELVIS] = W(B_PELVIS).t; p[P_SPINE1] = W(B_SPINE1).t; p[P_CHEST] = W(B_SPINE2).t; p[P_NECK] = W(B_NECK).t;
    const Xf& hd = W(B_HEAD);
    // three head points that are not in a line, so the head's turn is always clear
    V3 hx = Norm(hd.r[0]), hy = Norm(hd.r[1], V3(0, 0, 1)), hz = Norm(Cross(hx, hy), V3(1, 0, 0));
    p[P_HEAD] = hd.t; p[P_HTOP] = hd.t + hx * 7 + hz * 2.5f; p[P_HSIDE] = hd.t + hx * 3 + hy * 3.5f;
    for (auto& c : kChains) {
        p[c.pt[0]] = W(c.bone[0]).t; p[c.pt[1]] = W(c.bone[1]).t; p[c.pt[2]] = W(c.bone[2]).t;
        if (c.arm) p[c.pt[3]] = W(c.bone[2]).t + Norm(W(c.bone[2]).r[0]) * 6;
        else p[c.pt[3]] = W(c.left ? B_LTOE : B_RTOE).t;
    }
}

void ReadWorld(Body* b, Xf* w) {
    for (int i = 0; i < b->nb; i++) w[i] = ReadXf(BoneRec(b, i) + 0x18);
}

void InitCluster(Body* b, Cluster& c, const int* idx, int n) {
    c.n = n; c.idx = idx;
    V3 com; float m = 0;
    for (int i = 0; i < n; i++) { com += b->p[idx[i]] * kMass[idx[i]]; m += kMass[idx[i]]; }
    com *= 1.0f / m;
    c.com0 = c.com = com;
    for (int i = 0; i < n; i++) c.rest[i] = b->p[idx[i]] - com;
    c.q = Q();
}

// Best rotation of the starting shape onto the points now, then put the points on that shape.
void ShapeMatch(Body* b, Cluster& c) {
    V3 com; float m = 0;
    for (int i = 0; i < c.n; i++) { com += b->p[c.idx[i]] * kMass[c.idx[i]]; m += kMass[c.idx[i]]; }
    com *= 1.0f / m;
    V3 a[3];   // columns of A = sum m (p - com) rest^T
    for (int i = 0; i < c.n; i++) {
        V3 d = (b->p[c.idx[i]] - com) * kMass[c.idx[i]];
        const V3& r = c.rest[i];
        a[0] += d * r.x; a[1] += d * r.y; a[2] += d * r.z;
    }
    Q q = c.q;
    for (int it = 0; it < 10; it++) {
        V3 r0 = Rot(q, V3(1, 0, 0)), r1 = Rot(q, V3(0, 1, 0)), r2 = Rot(q, V3(0, 0, 1));
        V3 om = Cross(r0, a[0]) + Cross(r1, a[1]) + Cross(r2, a[2]);
        float den = Fabs(Dot(r0, a[0]) + Dot(r1, a[1]) + Dot(r2, a[2])) + 1e-9f;
        om *= 1.0f / den;
        float w = Len(om);
        if (w < 1e-7f) break;
        q = Normalize(Mul(AxisAngle(om * (1.0f / w), w), q));
    }
    // never turn by more than a little per pass: a squashed shape can otherwise fit "flipped over"
    Q dq = Mul(q, Conj(c.q));
    float dang = 2 * Atan2(Sqrt(dq.x * dq.x + dq.y * dq.y + dq.z * dq.z), dq.w < 0 ? -dq.w : dq.w);
    if (dang > 0.1f) q = Normalize(Mul(Partial(dq, 0.1f / dang), c.q));
    c.q = q; c.com = com;
    for (int i = 0; i < c.n; i++) b->p[c.idx[i]] = com + Rot(q, c.rest[i]);
}

// Rotation of each moved bone since the start, from the points now
void UpdateBoneRotations(Body* b) {
    for (int k : kLowerBones) b->qBone[k] = b->torso.q;
    for (int k : kUpperBones) b->qBone[k] = b->upper.q;
    b->qBone[B_HEAD] = b->head.q;
    for (auto& c : kChains) {
        Q par = c.arm ? b->upper.q : b->torso.q;
        for (int k = 0; k < 3; k++) {
            V3 d0 = Norm(b->p0[c.pt[k + 1]] - b->p0[c.pt[k]]);
            V3 pred = Rot(par, d0);
            V3 act = Norm(b->p[c.pt[k + 1]] - b->p[c.pt[k]], pred);
            par = Normalize(Mul(Swing(pred, act), par));
            b->qBone[c.bone[k]] = par;
        }
    }
}

// Turn the points from index `from` of a chain about `pivot`
void TurnChain(Body* b, const Chain& c, int from, const V3& pivot, const Q& q) {
    for (int k = from; k < 4; k++) b->p[c.pt[k]] = pivot + Rot(q, b->p[c.pt[k]] - pivot);
}

float RangeAt(const float* r, float ca, float sa) {   // elliptical blend of the four limits (radians)
    float a = (ca >= 0 ? r[0] : r[2]) * kDeg, o = (sa >= 0 ? r[1] : r[3]) * kDeg;
    float x = ca / a, y = sa / o;
    return 1.0f / Sqrt(x * x + y * y + 1e-12f);
}
// Angle of a limb from straight down, and its direction around the body
void LimbAngles(Body* b, const Chain& c, const V3& d, float* phi, float* ca, float* sa, V3* U, V3* F, V3* O) {
    const Q& tq = c.arm ? b->upper.q : b->torso.q;
    *U = Rot(tq, b->up0);
    V3 L = Rot(tq, b->left0);
    *F = Rot(tq, b->front0);
    *O = c.left ? L : -L;
    V3 down = -*U;
    float cd = Dot(d, down); cd = cd > 1 ? 1 : cd < -1 ? -1 : cd;
    *phi = Acos(cd);
    float fx = Dot(d, *F), ox = Dot(d, *O);
    float l = Sqrt(fx * fx + ox * ox);
    if (l < 1e-5f) { *ca = 1; *sa = 0; } else { *ca = fx / l; *sa = ox / l; }
}

void JointLimits(Body* b) {
    UpdateBoneRotations(b);
    // spine: the chest bends against the hips only so far, and twists only a little
    {
        V3 u0 = Norm(b->p0[P_NECK] - b->p0[P_SPINE1]);
        V3 want0 = Rot(b->torso.q, u0);
        V3 u = Norm(b->p[P_NECK] - b->p[P_SPINE1], want0);
        float ang = Acos(Dot(u, want0)), lim = 35 * kDeg;
        Q q;
        bool turn = false;
        if (ang > lim) { q = Partial(Swing(u, Norm(Rot(AxisAngle(Norm(Cross(want0, u), V3(1, 0, 0)), lim), want0))), kLimitK); turn = true; }
        // twist: the shoulders' line against the hips' line
        V3 sl = b->p[P_LSH] - b->p[P_RSH], hl = Rot(b->torso.q, Norm(b->p0[P_LSH] - b->p0[P_RSH]));
        V3 sp = Norm(sl - u * Dot(sl, u), hl), hp = Norm(hl - u * Dot(hl, u), sp);
        float tw = Atan2(Dot(Cross(hp, sp), u), Dot(hp, sp)), tl = 25 * kDeg;
        if (tw > tl || tw < -tl) { q = Mul(AxisAngle(u, (tw > 0 ? tl - tw : -tl - tw) * kLimitK), q); turn = true; }
        if (turn) {
            V3 pv = b->p[P_SPINE1];
            const int moved[] = {P_CHEST, P_NECK, P_LSH, P_RSH, P_HEAD, P_HTOP, P_HSIDE, P_LEL, P_LWR, P_LTIP, P_REL, P_RWR, P_RTIP};
            for (int i : moved) b->p[i] = pv + Rot(q, b->p[i] - pv);
            b->upper.q = Normalize(Mul(q, b->upper.q)); b->head.q = Normalize(Mul(q, b->head.q));
        }
    }
    // neck: head stays within a cone around the body's up direction
    {
        V3 U = Rot(b->upper.q, b->up0);
        V3 hu = Norm(b->p[P_HTOP] - b->p[P_HEAD], U);
        float lim = kNeckCone * kDeg + b->neckExtra;
        float ang = Acos(Fmax(-1.f, Fmin(1.f, Dot(hu, U))));
        if (ang > lim) {
            V3 axis = Norm(Cross(U, hu), Norm(Cross(U, V3(1, 0, 0))));
            V3 want = Rot(AxisAngle(axis, lim), U);
            Q q = Partial(Swing(hu, want), kLimitK);
            V3 pv = b->p[P_NECK];
            const int moved[3] = {P_HEAD, P_HTOP, P_HSIDE};
            for (int i : moved) b->p[i] = pv + Rot(q, b->p[i] - pv);
            b->head.q = Normalize(Mul(q, b->head.q));   // the head's fit turns with it (else it pulls back)
        }
        // and turns left / right only so far: compare the side of the head with where it would be
        // if the head had kept its starting turn relative to the body
        V3 hu2 = Norm(b->p[P_HTOP] - b->p[P_HEAD], U);
        V3 hu0 = Rot(b->upper.q, Norm(b->p0[P_HTOP] - b->p0[P_HEAD]));
        V3 ref = Rot(Swing(hu0, hu2), Rot(b->upper.q, Norm(b->p0[P_HSIDE] - b->p0[P_HEAD])));
        V3 side = b->p[P_HSIDE] - b->p[P_HEAD];
        V3 sp = Norm(side - hu2 * Dot(side, hu2), ref), rp = Norm(ref - hu2 * Dot(ref, hu2), sp);
        float tw = Atan2(Dot(Cross(rp, sp), hu2), Dot(rp, sp));
        float tlim = kNeckTwist * kDeg;
#ifdef RAG_HARNESS
        g_dbgTwist = tw / kDeg;
#endif
        if (tw > tlim || tw < -tlim) {
            float back = (tw > 0 ? tlim - tw : -tlim - tw) * kLimitK;
            Q tq = AxisAngle(hu2, back);
            V3 pv = b->p[P_HEAD];
            const int moved[3] = {P_HTOP, P_HSIDE, P_NECK};
            for (int i : moved) if (i != P_NECK) b->p[i] = pv + Rot(tq, b->p[i] - pv);
            b->head.q = Normalize(Mul(tq, b->head.q));
        }
    }
    for (int ci = 0; ci < 4; ci++) {
        const Chain& c = kChains[ci];
        // hip / shoulder range
        V3 root = b->p[c.pt[0]];
        V3 d = Norm(b->p[c.pt[1]] - root);
        float phi, ca, sa; V3 U, F, O;
        LimbAngles(b, c, d, &phi, &ca, &sa, &U, &F, &O);
        float lim = RangeAt(c.arm ? kShoulderRange : kHipRange, ca, sa) + b->limbExtra[ci];
        if (lim < kPi && phi > lim) {
            V3 want = -U * Cos(lim) + (F * ca + O * sa) * Sin(lim);
            TurnChain(b, c, 1, root, Partial(Swing(d, Norm(want, d)), kLimitK));
        }
        UpdateBoneRotations(b);
        // knee / elbow: bends one way only, and not past its limit
        {
            V3 mid = b->p[c.pt[1]];
            V3 x = Norm(mid - b->p[c.pt[0]]);
            V3 bend = Rot(b->qBone[c.bone[0]], b->bend0[ci]);
            bend = Norm(bend - x * Dot(bend, x), bend);
            V3 e = Norm(b->p[c.pt[2]] - mid, x);
            float ex = Dot(e, x), eb = Dot(e, bend);
            if (eb < 0) eb = 0;
            float th = Atan2(eb, ex), maxB = (c.arm ? kElbowMax : kKneeMax) * kDeg;
            if (th > maxB) th = maxB;
            V3 want = x * Cos(th) + bend * Sin(th);
            if (Dot(want, e) < 0.99999f) TurnChain(b, c, 2, mid, Partial(Swing(e, want), kLimitK));
        }
        UpdateBoneRotations(b);
        // ankle / wrist: within a cone of where it pointed at the start (relative to the lower leg / arm)
        {
            V3 j = b->p[c.pt[2]];
            V3 d0 = Norm(b->p0[c.pt[3]] - b->p0[c.pt[2]]);
            V3 ref = Rot(b->qBone[c.bone[1]], d0);
            V3 e = Norm(b->p[c.pt[3]] - j, ref);
            float lim2 = (c.arm ? kWristCone : kAnkleCone) * kDeg;
            float ang = Acos(Fmax(-1.f, Fmin(1.f, Dot(e, ref))));
            if (ang > lim2) {
                V3 axis = Norm(Cross(ref, e), Norm(Cross(ref, V3(0, 1, 0)), V3(1, 0, 0)));
                V3 want = Rot(AxisAngle(axis, lim2), ref);
                b->p[c.pt[3]] = j + Rot(Partial(Swing(e, want), kLimitK), b->p[c.pt[3]] - j);
            }
        }
    }
}

void Lengths(Body* b) {
    for (int ci = 0; ci < 4; ci++) {
        const Chain& c = kChains[ci];
        for (int k = 0; k < 3; k++) {
            int i = c.pt[k], j = c.pt[k + 1];
            V3 d = b->p[j] - b->p[i];
            float l = Len(d);
            if (l < 1e-5f) continue;
            float wi = b->invM[i], wj = b->invM[j];
            float corr = (l - b->segLen[ci][k]) / (l * (wi + wj));
            b->p[i] += d * (corr * wi);
            b->p[j] -= d * (corr * wj);
        }
    }
}

void SelfCollide(Body* b) {
    for (int i = 0; i < NP; i++) {
        if (kGroup[i] == 0) continue;
        for (int j = 0; j < NP; j++) {
            if (kGroup[j] == kGroup[i] || (kGroup[j] != 0 && j < i)) continue;
            // hands and legs: a sagging knee would shovel a hanging hand upwards; they may overlap a little
            if ((kGroup[i] == 1 || kGroup[i] == 2) && (kGroup[j] == 3 || kGroup[j] == 4)) continue;
            if ((kGroup[j] == 1 || kGroup[j] == 2) && (kGroup[i] == 3 || kGroup[i] == 4)) continue;
            // same for hands against the hips (hands hang right beside them)
            bool hand = i == P_LWR || i == P_LTIP || i == P_RWR || i == P_RTIP;
            if (hand && (j == P_PELVIS || j == P_LHIP || j == P_RHIP)) continue;
            V3 d = b->p[i] - b->p[j];
            float r = b->minDist[i][j];
            float l2 = Dot(d, d);
            if (l2 >= r * r || l2 < 1e-8f) continue;
            float l = Sqrt(l2);
            float wi = b->invM[i], wj = b->invM[j];
            float corr = 0.5f * (r - l) / (l * (wi + wj));
            b->p[i] += d * (corr * wi);
            b->p[j] -= d * (corr * wj);
        }
    }
}

// Points that start inside a wall or the floor (a hand through a wall in the death animation)
// are brought back to the room side, seen from the chest.
void FixStartPenetration(Body* b) {
    V3 h, n;
    V3 c = b->p[P_CHEST];
    if (Trace(b, c + V3(0, 12, 0), c, &h, &n)) c = h + n * kWorldR[P_CHEST];
    for (int i = 0; i < NP; i++) {
        if (i == P_CHEST) continue;
        if (Trace(b, c, b->p[i], &h, &n)) b->p[i] = h + n * kWorldR[i];
    }
    b->p[P_CHEST] = c;
}

float Muscle(Body* b) {   // 1 at the start, fading to 0
    if (b->muscleTime <= 0 || b->simTime >= b->muscleTime) return 0;
    // full strength for the first half, then giving way
    float t = b->simTime / b->muscleTime;
    if (t < 0.35f) return 1;
    float u = (t - 0.35f) / 0.65f;
    return 1 - u * u * (3 - 2 * u);
}
void ApplyHit(Body* b, const Hit& h) {
    float best = 0;
    float w[NP];
    for (int i = 0; i < NP; i++) {
        V3 r = b->p[i] - h.from;
        float t = Dot(r, h.dir);
        float d = t < 0 ? Len(r) : Len(r - h.dir * t);
        w[i] = d < 12 ? 1 - d / 12 : 0;
        if (w[i] > best) best = w[i];
    }
    if (best <= 0) {   // the bullet line misses the moved body: use the wound position
        for (int i = 0; i < NP; i++) { float d = Len(b->p[i] - h.pos); w[i] = d < 16 ? 1 - d / 16 : 0; }
    }
    float push = 60 * g_rc.bulletPush;
    for (int i = 0; i < NP; i++) if (w[i] > 0) b->v[i] += h.dir * (push * w[i]);
    // while still on its feet, a hit makes the whole body stagger
    float m = Muscle(b);
    if (m > 0) { V3 st = h.dir; st.y = 0; for (int i = 0; i < NP; i++) b->v[i] += st * (55 * g_rc.bulletPush * m); }
}

bool Activate(Body* b, bool byHit) {
    if (*(int*)(b->skel + 0x88)) RunFk(b->skel);
    for (int i = 0; i < b->nb; i++) {
        b->world0[i] = ReadXf(BoneRec(b, i) + 0x18);
        b->local0[i] = ReadXf(BoneRec(b, i) + 0x48);
    }
    Xf rb = RootB(b);
    if (!(Fabs(XDet(rb)) > 1e-4f) || !Finite(rb.t)) { Log("'%s': root matrix not usable - left to the game", b->name); return false; }
    // check our understanding of the skeleton: rebuild every bone from its parent
    float err = 0;
    for (int i = 0; i < b->nb; i++) {
        Xf w = XMul(b->local0[i], b->parent[i] < 0 ? rb : b->world0[b->parent[i]]);
        float e = XDiff(w, b->world0[i]);
        if (e > err) err = e;
    }
    if (!(err < 0.02f)) {
        Log("'%s': the skeleton does not follow the expected rules (error %.3f) - left to the game", b->name, err);
        return false;
    }
    PointsFromWorld(b, b->world0, b->p);
    double now = Now();
    for (int i = 0; i < NP; i++) {
        b->v[i] = V3();
        if (!byHit && b->lastValid && now - b->lastT > 0.004 && now - b->lastT < 0.25) {
            V3 v = (b->p[i] - b->lastP[i]) * (float)(1.0 / (now - b->lastT));
            float s = Len(v);
            b->v[i] = s > 150 ? v * (150 / s) : v;
        }
        b->invM[i] = 1.0f / kMass[i];
    }
    float hips = FloorBelow(b, b->p[P_PELVIS]);
    if (!byHit && !g_rc.alreadyLying && hips < 12) {
        Log("'%s': already lying still (hips %.0f above the floor) - left as it is unless shot", b->name, hips);
        b->state = S_LYING; b->tLying = GetTickCount();
        return true;
    }
    FixStartPenetration(b);
    for (int i = 0; i < NP; i++) b->p0[i] = b->p[i];
    for (int ci = 0; ci < 4; ci++)
        for (int k = 0; k < 3; k++) b->segLen[ci][k] = Len(b->p[kChains[ci].pt[k + 1]] - b->p[kChains[ci].pt[k]]);
    for (int i = 0; i < NP; i++)
        for (int j = 0; j < NP; j++) {
            float r = kSelfR[i] + kSelfR[j], d0 = Len(b->p[i] - b->p[j]);
            b->minDist[i][j] = d0 < r ? d0 * 0.9f : r;
        }
    InitCluster(b, b->torso, kLowerPts, 4);
    InitCluster(b, b->upper, kUpperPts, 5);
    InitCluster(b, b->head, kHeadPts, 4);
    // the body's own directions
    V3 U = Norm(b->p[P_CHEST] - b->p[P_PELVIS], V3(0, 1, 0));
    V3 L = (b->p[P_LHIP] - b->p[P_RHIP]) + (b->p[P_LSH] - b->p[P_RSH]);
    L = Norm(L - U * Dot(L, U), Norm(Cross(U, V3(1, 0, 0))));
    V3 F = Cross(U, L);
    V3 est = (b->p[P_LTOE] - b->p[P_LAN]) + (b->p[P_RTOE] - b->p[P_RAN]);
    for (int s = 0; s < 2; s++) {   // knees point to the front too
        const Chain& c = kChains[2 + s];
        V3 midHA = (b->p[c.pt[0]] + b->p[c.pt[2]]) * 0.5f;
        est += (b->p[c.pt[1]] - midHA) * 0.5f;
    }
    bool sure = Fabs(Dot(F, Norm(est))) > 0.3f;
    if (Dot(F, est) < 0) F = -F;
    b->up0 = U; b->left0 = L; b->front0 = F;
    if (!g_loggedFront) {
        g_loggedFront = true;
        const Xf& pw = b->world0[b->bi[B_PELVIS]];
        Log("front of the body in pelvis axes: %.2f, %.2f, %.2f (%s)", Dot(F, Norm(pw.r[0])), Dot(F, Norm(pw.r[1])),
            Dot(F, Norm(pw.r[2])), sure ? "from feet and knees" : "feet and knees unclear");
    }
    // limb ranges, knee and elbow bend directions
    for (int ci = 0; ci < 4; ci++) {
        const Chain& c = kChains[ci];
        V3 root = b->p[c.pt[0]];
        V3 d = Norm(b->p[c.pt[1]] - root);
        float phi, ca, sa; V3 u, f, o;
        LimbAngles(b, c, d, &phi, &ca, &sa, &u, &f, &o);
        float lim = RangeAt(c.arm ? kShoulderRange : kHipRange, ca, sa);
        b->limbExtra[ci] = phi > lim ? phi - lim + 5 * kDeg : 0;
        V3 x = d, e = Norm(b->p[c.pt[2]] - b->p[c.pt[1]], d);
        V3 w = e - x * Dot(e, x);
        if (Len(w) > Sin(20 * kDeg)) b->bend0[ci] = Norm(w);
        else {
            V3 y = -b->world0[b->bi[c.bone[0]]].r[1];   // the game's poses bend towards -y of the upper bone
            y = y - x * Dot(y, x);
            b->bend0[ci] = Norm(y, Norm(c.arm ? F - x * Dot(F, x) : -F - x * Dot(-F, x), V3(0, 1, 0)));
        }
    }
    {
        V3 hu = Norm(b->p[P_HTOP] - b->p[P_HEAD], U);
        float a0 = Acos(Fmax(-1.f, Fmin(1.f, Dot(hu, U))));
        b->neckExtra = a0 > kNeckCone * kDeg ? a0 - kNeckCone * kDeg + 5 * kDeg : 0;
    }
    UpdateBoneRotations(b);
    for (int i = 0; i < NP; i++) b->contact[i] = false;
    b->simTime = 0; b->stillTime = 0; b->stillCount = 0; b->snapTime = 0;
    for (int i = 0; i < NP; i++) b->snap[i] = b->p[i];
    b->startPelvis = b->p[P_PELVIS]; b->startHips = hips;
    // standing when it died: the muscles try to keep it up for a moment
    b->muscleTime = 0; b->stepFoot = -1; b->steps = 0; b->planted[0] = b->planted[1] = false;
    if (g_rc.stumble > 0 && !byHit && hips > 25 && b->up0.y > 0.6f) {
        b->muscleTime = 0.7f * g_rc.stumble;
        for (int leg = 0; leg < 2; leg++) b->legLen0[leg] = Len(b->p[kChains[2 + leg].pt[0]] - b->p[kChains[2 + leg].pt[2]]);
    }
    b->state = S_SIM;
    QueryPerformanceCounter(&b->lastQpc);
    Log("'%s': ragdoll started (hips %.0f above the floor%s%s; skeleton check %.4f)", b->name, hips,
        byHit ? ", shot while lying" : "", b->muscleTime > 0 ? ", stumbling" : "", err);
    return true;
}

// Find the surface each point would run into on its way from where it was (outside) to where
// it is heading; remembered as a plane the point must stay in front of.
// The point on the side of the head only fixes which way the head faces; the head's centre and top
// meet walls and floors. (Pushing the side point would twist the head round against the neck.)
inline bool Collides(int i) { return i != P_HSIDE && i != P_HTOP; }

void FindContacts(Body* b, const V3* old) {
    for (int i = 0; i < NP; i++) {
        if (!Collides(i)) { b->contact[i] = false; continue; }
        if (b->contact[i]) {
            if (Dot(b->planeN[i], old[i]) - b->planeFull[i] > 1.5f) b->contact[i] = false;   // moved away
            else b->planeD[i] = Fmin(b->planeFull[i], b->planeD[i] + 0.25f);                // ease out of the surface
        }
        if (DBG_OFF(4)) { b->contact[i] = false; continue; }
        V3 d = b->p[i] - old[i];
        float l = Len(d);
        V3 dir = l > 1e-4f ? d * (1.0f / l) : V3(0, -1, 0);
        V3 hit, n;
        bool got = Trace(b, old[i], b->p[i] + dir * kWorldR[i], &hit, &n);
        // also look straight down by the point's radius: catches resting and sliding on a floor
        if (!got && dir.y > -0.7f && !b->contact[i]) got = Trace(b, old[i], b->p[i] - V3(0, kWorldR[i], 0), &hit, &n);
        if (got) {
            float full = Dot(n, hit) + kWorldR[i], cur = Dot(n, old[i]);
            b->contact[i] = true; b->planeN[i] = n; b->planeFull[i] = full;
            // a point already closer than its radius is eased out, not thrown out
            b->planeD[i] = cur < full ? Fmin(full, cur + 0.25f) : full;
        }
    }
}
void KeepOut(Body* b) {
    for (int i = 0; i < NP; i++) {
        if (!b->contact[i]) continue;
        float pen = b->planeD[i] - Dot(b->planeN[i], b->p[i]);
        if (pen > 0) b->p[i] += b->planeN[i] * pen;
    }
}

V3 CentreOfMass(Body* b) {
    V3 c; float m = 0;
    for (int i = 0; i < NP; i++) { c += b->p[i] * kMass[i]; m += kMass[i]; }
    return c * (1.0f / m);
}
V3 ComVelocity(Body* b) {
    V3 c; float m = 0;
    for (int i = 0; i < NP; i++) { c += b->v[i] * kMass[i]; m += kMass[i]; }
    return c * (1.0f / m);
}

// Once per small step: when the body leans past its feet, a foot steps under it
void PlanStep(Body* b, float h) {
    float s = Muscle(b);
    if (b->stepFoot >= 0) {
        b->stepT += h / b->stepDur;
        if (b->stepT >= 1) { b->stepFoot = -1; b->steps++; }
        return;
    }
    if (s < 0.3f || b->steps >= 2) return;
    V3 com = CentreOfMass(b), vel = ComVelocity(b);
    V3 la = b->p[P_LAN], ra = b->p[P_RAN];
    if (!b->planted[0] && !b->planted[1]) return;            // not standing on anything
    V3 mid = (la + ra) * 0.5f;
    V3 lean = com + vel * 0.15f - mid; lean.y = 0;
    float l = Len(lean);
    if (l < 5) return;
    V3 dir = lean * (1.0f / l);
    // the foot further behind the lean moves
    int foot = Dot(la - mid, dir) < Dot(ra - mid, dir) ? 0 : 1;
    V3 from = foot == 0 ? la : ra;
    // dying people shuffle: short, uneven steps that barely leave the floor
    uint32_t r = (uint32_t)(uintptr_t)b->chr * 2654435761u + b->steps * 40503u;
    float r1 = ((r >> 8) & 255) / 255.f, r2 = ((r >> 16) & 255) / 255.f, r3 = ((r >> 24) & 255) / 255.f;
    V3 side = Cross(V3(0, 1, 0), dir);
    V3 shift = dir * (l * (0.8f + 0.4f * r1) + 2) + side * ((r2 - 0.5f) * 6);
    float sl = Len(shift); if (sl > 18) shift = shift * (18 / sl);
    // only onto floor at the same height (never up onto furniture or down a step)
    V3 to = from + shift, hit, n;
    if (!Trace(b, to + V3(0, 20, 0), to - V3(0, 30, 0), &hit, &n) || n.y < 0.7f || Fabs(hit.y + kWorldR[P_LAN] - from.y) > 4) return;
    if (Trace(b, from + V3(0, 4, 0), to + V3(0, 4, 0), &hit, &n)) return;   // something in the way
    b->stepFoot = foot; b->stepT = 0; b->stepFrom = from; b->stepTo = to;
    b->stepDur = 0.22f + 0.14f * r3; b->stepLift = 1.5f + 2.5f * r1;
    b->planted[foot] = false;
}

// Inside the constraint passes: legs hold the body up, the torso tries to stay upright, limbs keep
// their pose, and a stepping foot moves along its path. All of it fades out over about a second.
void Muscles(Body* b) {
    float s = Muscle(b);
    if (s <= 0) return;
    // limbs keep their starting pose relative to the torso (arms only a little)
    for (int ci = 0; ci < 4; ci++) {
        const Chain& c = kChains[ci];
        if (c.arm) continue;                     // arms hang loose
        float w = 0.04f * s;
        for (int k = 1; k < 4; k++) {
            int i = c.pt[k];
            if (!c.arm && k >= 2 && (b->stepFoot == ci - 2 || b->planted[ci - 2])) continue;
            V3 target = b->torso.com + Rot(b->torso.q, b->p0[i] - b->torso.com0);
            b->p[i] += (target - b->p[i]) * w;
        }
    }
    // legs push the hips up to their standing length
    for (int leg = 0; leg < 2; leg++) {
        const Chain& c = kChains[2 + leg];
        if (b->stepFoot == leg) continue;
        V3 d = b->p[c.pt[0]] - b->p[c.pt[2]];
        float l = Len(d);
        float give = b->simTime / b->muscleTime;              // knees sag from the start...
        float want = b->legLen0[leg] * (0.97f - 0.17f * give) * (0.85f + 0.15f * s);   // ...and give way at the end
        if (l < 1e-3f) continue;
        float high = b->p[c.pt[0]].y - b->p[c.pt[2]].y;
        if (l > want) {   // hips higher than the legs can hold: they drop and the knees bend forward
            if (high <= want) continue;     // a leaning leg is long but not high: that is for a step to fix
            float over = (high - want) * 0.12f;
            b->p[c.pt[0]] -= d * (over / l);
            b->p[c.pt[1]] += Rot(b->torso.q, b->front0) * over;
            continue;
        }
        V3 push = d * ((want - l) / l * 0.3f * s);
        // the legs hold the hips up, but never lift them above where they started
        float room = b->startPelvis.y + 1 - b->p[P_PELVIS].y;
        if (push.y * 0.7f > room) push *= room > 0 ? room / (push.y * 0.7f) : 0;
        b->p[c.pt[0]] += push * 0.7f;            // the hip rises...
        b->p[c.pt[2]] -= push * 0.3f;            // ...and the foot presses down (the floor holds it)
    }
    // the torso leans back towards upright, turning about the hips
    {
        V3 U = Rot(b->torso.q, b->up0);
        V3 axis = Cross(U, V3(0, 1, 0));
        float sa = Len(axis);
        if (sa > 1e-4f) {
            // only while the legs still carry the body (not once it has sunk to its knees)
            float hipH = ((b->p[P_LHIP].y - b->p[P_LAN].y) + (b->p[P_RHIP].y - b->p[P_RAN].y)) / (b->legLen0[0] + b->legLen0[1]);
            float carry = hipH > 0.75f ? 1 : hipH < 0.5f ? 0 : (hipH - 0.5f) / 0.25f;
            float ang = Atan2(sa, U.y) * 0.015f * s * carry;
            Q q = AxisAngle(axis * (1.0f / sa), ang);
            V3 piv = (b->p[P_LHIP] + b->p[P_RHIP]) * 0.5f;
            for (int i = 0; i < NP; i++) {
                if (kGroup[i] != 0) continue;   // the trunk and head only: arms just hang from the shoulders
                b->p[i] = piv + Rot(q, b->p[i] - piv);
            }
        }
    }
    // a stepping foot follows its arc (lifted in the middle)
    if (b->stepFoot >= 0) {
        const Chain& c = kChains[2 + b->stepFoot];
        float t = b->stepT > 1 ? 1 : b->stepT;
        float e = t * t * (3 - 2 * t);           // slow start and end
        V3 want = b->stepFrom + (b->stepTo - b->stepFrom) * e + V3(0, b->stepLift * Sin(t * kPi), 0);
        V3 d = (want - b->p[c.pt[2]]) * (0.5f * s + 0.2f);
        b->p[c.pt[2]] += d;
        b->p[c.pt[3]] += d;
    }
}

#ifdef RAG_HARNESS
float TwistNow(Body* b) {
    V3 U = Rot(b->upper.q, b->up0);
    V3 hu2 = Norm(b->p[P_HTOP] - b->p[P_HEAD], U);
    V3 hu0 = Rot(b->upper.q, Norm(b->p0[P_HTOP] - b->p0[P_HEAD]));
    V3 ref = Rot(Swing(hu0, hu2), Rot(b->upper.q, Norm(b->p0[P_HSIDE] - b->p0[P_HEAD])));
    V3 side = b->p[P_HSIDE] - b->p[P_HEAD];
    V3 sp = Norm(side - hu2 * Dot(side, hu2), ref), rp = Norm(ref - hu2 * Dot(ref, hu2), sp);
    return Atan2(Dot(Cross(rp, sp), hu2), Dot(rp, sp)) / kDeg;
}
float g_tw; const char* g_twStage;
void TW(Body* b, const char* st) {
    float t = TwistNow(b), d = t - g_tw;
    if (d > 180) d -= 360; if (d < -180) d += 360;
    if (d > 25 || d < -25) ::HarnessPrint(st, g_tw, t);
    g_tw = t;
}
#define TWS(x) TW(b, x)
#else
#define TWS(x)
#endif

// Planted feet: ankle and toe keep their place on the floor (they may still lift and turn)
void PinFeet(Body* b) {
    for (int leg = 0; leg < 2; leg++) {
        if (!b->planted[leg]) continue;
        const Chain& c = kChains[2 + leg];
        V3& a = b->p[c.pt[2]]; V3& t = b->p[c.pt[3]];
        a.x = b->plantAnkle[leg].x; a.z = b->plantAnkle[leg].z;
        t.x = b->plantToe[leg].x; t.z = b->plantToe[leg].z;
    }
}
void UpdatePlants(Body* b) {
    float s = Muscle(b);
    for (int leg = 0; leg < 2; leg++) {
        const Chain& c = kChains[2 + leg];
        bool down = s > 0.15f && b->stepFoot != leg && (b->contact[c.pt[2]] || b->contact[c.pt[3]]);
        // pulled away from it (shoved, or the body pushed by a wall): the foot slips
        if (down && b->planted[leg] && Len(b->p[c.pt[0]] - b->plantAnkle[leg]) > b->legLen0[leg] * 1.03f) down = false;
        if (down && !b->planted[leg]) { b->plantAnkle[leg] = b->p[c.pt[2]]; b->plantToe[leg] = b->p[c.pt[3]]; }
        b->planted[leg] = down;
    }
}

void Step(Body* b, float h) {
    V3 g(0, -386.0f * g_rc.gravity, 0);
    float damp = 0.4f + (b->simTime > 3 ? (b->simTime - 3) * 1.5f : 0);
    float keep = 1 - h * damp; if (keep < 0) keep = 0;
    V3 old[NP];
    for (int i = 0; i < NP; i++) {
        old[i] = b->p[i];
        b->v[i] = (b->v[i] + g * h) * keep;
        b->p[i] += b->v[i] * h;
    }
    float kePre = 0;
    for (int i = 0; i < NP; i++) kePre += kMass[i] * Dot(b->v[i], b->v[i]);
    TWS("integrate");
    PlanStep(b, h);
    FindContacts(b, old);
    if (b->stepFoot >= 0) {   // the stepping foot is in the air
        const Chain& c = kChains[2 + b->stepFoot];
        b->contact[c.pt[2]] = b->contact[c.pt[3]] = b->stepT > 0.85f;
    }
    UpdatePlants(b);
    for (int it = 0; it < 6; it++) {
        Lengths(b); TWS("lengths");
        if (!DBG_OFF(8)) { ShapeMatch(b, b->torso); ShapeMatch(b, b->upper); TWS("torso"); ShapeMatch(b, b->head); TWS("head"); }
        if (!DBG_OFF(1)) JointLimits(b);
        TWS("limits");
        Muscles(b); TWS("muscles");
        if (!DBG_OFF(2)) SelfCollide(b);
        TWS("self");
        KeepOut(b); TWS("keepout");
        PinFeet(b);
    }
    // finish on the hard rules: bone lengths and the rigid torso and head
    Lengths(b);
    if (!DBG_OFF(8)) { ShapeMatch(b, b->torso); ShapeMatch(b, b->upper); ShapeMatch(b, b->head); }
    KeepOut(b);
    Lengths(b);   // limbs caught on an edge: a little into the surface beats a stretched arm
    // safety: a point the other parts dragged through a surface goes back to its near side
    if (!DBG_OFF(4)) {
        for (int i = 0; i < NP; i++) {
            if (!Collides(i)) continue;
            V3 hit, n;
            if (Trace(b, old[i], b->p[i], &hit, &n)) {
                b->p[i] = hit + n * Fmin(kWorldR[i], 0.5f + Len(hit - old[i]));
                b->contact[i] = true; b->planeN[i] = n; b->planeD[i] = Dot(n, b->p[i]);
                b->planeFull[i] = Dot(n, hit) + kWorldR[i];
            }
        }
    }
    TWS("safety");
    Lengths(b);   // a point put back on the near side of a wall drags its limb along
    // speeds from the motion; points on a surface lose the push into it and slide with friction
    float slide = Pow(1 - g_rc.friction, h * 30);
    for (int i = 0; i < NP; i++) {
        V3 v = (b->p[i] - old[i]) * (1.0f / h);
        if (b->contact[i]) {
            float vn = Dot(v, b->planeN[i]);
            if (vn < 0) vn = 0;
            if (vn > 15) vn = 15;    // being pushed out of a surface is not a throw
            V3 vt = v - b->planeN[i] * Dot(v, b->planeN[i]);
            vt *= slide;
            if (Len(vt) < 25 * g_rc.friction) vt = V3();   // resting on the surface: it sticks
            v = b->planeN[i] * vn + vt;
        }
        b->v[i] = v;
    }
    // the constraints may push points around, but never make the body faster than it was
    float kePost = 0;
    for (int i = 0; i < NP; i++) kePost += kMass[i] * Dot(b->v[i], b->v[i]);
    if (Muscle(b) > 0) kePre += 6000 * h;     // muscles may do a little work (no more than a person could)
    if (kePost > kePre && kePost > 1e-6f) {
        float sc = Sqrt(kePre / kePost);
        for (int i = 0; i < NP; i++) b->v[i] *= sc;
    }
    // the body's parts calm down relative to each other (joints and muscles are not springs)
    V3 mean; float m = 0;
    for (int i = 0; i < NP; i++) { mean += b->v[i] * kMass[i]; m += kMass[i]; }
    mean *= 1.0f / m;
    float k = 1 - 3.0f * h; if (k < 0) k = 0;
    for (int i = 0; i < NP; i++) b->v[i] = mean + (b->v[i] - mean) * k;
    // limp arms are heavy and slow: their swing against the shoulder dies away quickly
    float ka = 1 - 3.0f * h; if (ka < 0) ka = 0;
    for (int ci = 0; ci < 2; ci++) {
        const V3 vs = b->v[kChains[ci].pt[0]];
        for (int k2 = 1; k2 < 4; k2++) { V3& v = b->v[kChains[ci].pt[k2]]; v = vs + (v - vs) * ka; }
    }
    b->simTime += h;
}

bool Sane(Body* b) {
    for (int i = 0; i < NP; i++)
        if (!Finite(b->p[i]) || Len(b->p[i] - b->p[P_PELVIS]) > 400 || !Finite(b->v[i])) return false;
    return true;
}

// New bone matrices from the points, written as the game's local (parent-relative) matrices
void WritePose(Body* b) {
    UpdateBoneRotations(b);
    Xf w[64];
    Xf rb = RootB(b);
    for (int i = 0; i < b->nb; i++) {
        uint8_t* rec = BoneRec(b, i);
        const Xf& par = b->parent[i] < 0 ? rb : w[b->parent[i]];
        int r = b->role[i];
        if (r == 0) { w[i] = XMul(ReadXf(rec + 0x48), par); continue; }
        int k = 0;
        for (; k < B_COUNT; k++) if (b->bi[k] == i) break;
        if (r == 1 || r == 4) {
            const Cluster& cl = r == 1 ? b->torso : b->upper;
            w[i] = XRotate(b->world0[i], cl.q);
            w[i].t = cl.com + Rot(cl.q, b->world0[i].t - cl.com0);
        } else if (r == 2) {
            w[i] = XRotate(b->world0[i], b->head.q);
            w[i].t = b->head.com + Rot(b->head.q, b->world0[i].t - b->head.com0);
        } else {
            w[i] = XRotate(b->world0[i], b->qBone[k]);
            int pt = -1;
            for (auto& c : kChains) for (int s = 0; s < 3; s++) if (c.bone[s] == k) pt = c.pt[s];
            w[i].t = b->p[pt];
        }
        Xf inv;
        if (!XInverse(par, &inv)) continue;
        Xf local = XMul(w[i], inv);
        memcpy(rec + 0x48, &local, sizeof(Xf));
    }
    *(int*)(b->skel + 0x88) = 1;
}

void TakeHits(Body* b, bool apply) {
    for (int n = 0; n < g_hitCount; n++) {
        const Hit& h = g_hits[(g_hitHead - 1 - n + 32) % 32];
        if (h.chr != b->chr || (int)(h.tick - b->lastHitTick) <= 0) continue;
        if (apply) ApplyHit(b, h);
    }
    for (int n = 0; n < g_hitCount; n++) {
        const Hit& h = g_hits[(g_hitHead - 1 - n + 32) % 32];
        if (h.chr == b->chr && (int)(h.tick - b->lastHitTick) > 0) b->lastHitTick = h.tick;
    }
}
bool NewHit(Body* b, DWORD since) {
    for (int n = 0; n < g_hitCount; n++) {
        const Hit& h = g_hits[(g_hitHead - 1 - n + 32) % 32];
        if (h.chr == b->chr && (int)(h.tick - since) > 0 && (int)(h.tick - b->lastHitTick) > 0) return true;
    }
    return false;
}

// ---- which characters are dead ------------------------------------------------------------
void Scan() {
    for (int i = 0; i < g_nBodies; i++) g_bodies[i]->seen = false;
    uint8_t* eng = Engine();
    if (eng && Readable(eng, 0x4e0)) {
        uint8_t* s = *(uint8_t**)(eng + 0x4d8);
        int wrapOff = 0x4040, cntOff = 0x8040;
        if (!s) { s = *(uint8_t**)(eng + 0x4d4); wrapOff = 0x409c; cntOff = 0x809c; }
        uint8_t** skels = *(uint8_t***)(eng + 0x1b0);
        if (s && skels && Readable(s, cntOff + 4)) {
            int n = *(int*)(s + cntOff);
            if (n > 0 && n <= 0x1000) {
                uint8_t** wr = (uint8_t**)(s + wrapOff);
                for (int i = 0; i < n; i++) {
                    uint8_t* w = wr[i];
                    if (!w || !Readable(w, 0x38)) continue;
                    uint8_t* c = *(uint8_t**)(w + 0x34);
                    if (!c || !Readable(c, 0xdf4)) continue;
                    int st = c[0xdf0];
                    if (!(st == 4 || (st == 3 && g_rc.includeDowned))) continue;
                    if (!IsChar(c)) continue;
                    uint8_t* model = *(uint8_t**)(c + 0x2dc);
                    if (!model || !Readable(model, 0x38) || *(int*)(model + 0x2c) == -1) continue;
                    uint8_t** slot = skels + (*(uint32_t*)(model + 0x20) & 0xffff);
                    if (!Readable(slot, 4)) continue;
                    uint8_t* skel = *slot;
                    if (!skel || !Readable(skel, 0xa0)) continue;
                    Body* found = nullptr;
                    for (int k = 0; k < g_nBodies; k++) if (g_bodies[k]->skel == skel && g_bodies[k]->chr == c) found = g_bodies[k];
                    if (found) { found->seen = true; continue; }
                    if (g_nBodies >= kMaxBodies) continue;
                    Body* b = (Body*)calloc(1, sizeof(Body));
                    b->skel = skel; b->chr = c; b->seen = true;
                    memcpy(b->name, w + 0x12, 32); b->name[32] = 0;
                    // the shots that killed them (just before) count too: they set the stagger
                    b->state = S_WAIT; b->t0 = GetTickCount(); b->lastHitTick = b->t0 - 600;
                    b->nb = 0;
                    g_bodies[g_nBodies++] = b;
                }
            }
        }
    }
    for (int i = 0; i < g_nBodies;) {
        if (!g_bodies[i]->seen) { free(g_bodies[i]); g_bodies[i] = g_bodies[--g_nBodies]; }
        else i++;
    }
}

}  // namespace

#ifdef RAG_HARNESS
void RagDebugPoints(void (*print)(int i, float y, float vy, int contact, float d)) {
    if (!g_nBodies) return;
    Body* b = g_bodies[0];
    for (int i = 0; i < NP; i++) print(i, b->p[i].y, Len(b->v[i]), b->contact[i] ? (int)(b->planeN[i].y * 100) : -999, b->p[i].z);
}
#endif

extern "C" void __cdecl RagOnHit(const float* bullet, const uint32_t* args) {
    if (!g_rc.enabled || g_rc.bulletPush <= 0 || !Readable(bullet, 0x18) || !Readable(args, 0x14)) return;
    uint8_t* c = (uint8_t*)(uintptr_t)args[0];
    if (!c || !Readable(c, 0x28)) return;
    V3 from(bullet[0], bullet[1], bullet[2]), to(bullet[3], bullet[4], bullet[5]);
    V3 d = to - from;
    float l = Len(d);
    if (!(l > 0.001f && l < 1e6f)) return;
    const float* off = (const float*)(args + 2);
    V3 pos(*(float*)(c + 0x1c) + off[0], *(float*)(c + 0x20) + off[1], *(float*)(c + 0x24) + off[2]);
    if (!Finite(pos)) return;
    Hit& h = g_hits[g_hitHead];
    h.chr = c; h.tick = GetTickCount(); h.pos = pos; h.from = from; h.dir = d * (1.0f / l);
    if (h.tick == 0) h.tick = 1;
    g_hitHead = (g_hitHead + 1) % 32;
    if (g_hitCount < 32) g_hitCount++;
    if (g_hitLogs < 3) { g_hitLogs++; Log("bullet hit seen at %.0f, %.0f, %.0f", pos.x, pos.y, pos.z); }
}

extern "C" void __cdecl RagOnSkin(uint8_t* skin) {
    if (!g_rc.enabled || !skin || !Readable(skin, 0xb8)) return;
    DWORD tick = GetTickCount();
    if (tick - g_lastScan >= 100) { g_lastScan = tick; Scan(); }
    uint8_t* skel = *(uint8_t**)(skin + 0x78);
    if (!skel) return;
    Body* b = nullptr;
    for (int i = 0; i < g_nBodies; i++) if (g_bodies[i]->skel == skel) { b = g_bodies[i]; break; }
    if (!b || b->state == S_OFF || !Readable(skel, 0xa0)) return;
    if (b->nb == 0) {
        if (!Prepare(b)) { b->state = S_OFF; return; }
    } else if (*(int*)(skel + 0x54) != b->nb || *(uint8_t**)(skel + 0x50) != b->bones) {
        b->state = S_OFF; return;
    }
    switch (b->state) {
    case S_WAIT: {
        if (*(int*)(skel + 0x88)) RunFk(skel);
        Xf w[64];
        ReadWorld(b, w);
        if (tick - b->t0 >= (DWORD)(g_rc.delay * 1000)) {
            if (!Activate(b, false)) { b->state = S_OFF; return; }
            TakeHits(b, b->state == S_SIM);
            if (b->state == S_SIM) { WritePose(b); *(int*)(skin + 0xb4) = 0; }
            return;
        }
        PointsFromWorld(b, w, b->lastP);
        b->lastT = Now(); b->lastValid = true;
        return;
    }
    case S_LYING:
        if (NewHit(b, b->tLying)) {
            if (!Activate(b, true)) { b->state = S_OFF; return; }
            TakeHits(b, true);
            WritePose(b); *(int*)(skin + 0xb4) = 0;
        }
        return;
    case S_REST:
        if (NewHit(b, 0)) { b->state = S_SIM; b->stillTime = 0; b->stillCount = 0; if (b->simTime > 2) b->simTime = 2; QueryPerformanceCounter(&b->lastQpc); }
        else { WritePose(b); return; }
        // fall through: simulate again
    case S_SIM: {
        LARGE_INTEGER now, f; QueryPerformanceCounter(&now); QueryPerformanceFrequency(&f);
        float dt = (float)((double)(now.QuadPart - b->lastQpc.QuadPart) / (double)f.QuadPart);
        if (dt >= 0.004f) {
            b->lastQpc = now;
            if (dt > 0.05f) dt = 0.05f;
            TakeHits(b, true);
            int n = (int)ceil(dt * 120); if (n < 1) n = 1; if (n > 6) n = 6;
            for (int s = 0; s < n; s++) Step(b, dt / n);
            if (!Sane(b)) {
                Log("'%s': simulation went wrong - body left to the game", b->name);
                b->state = S_OFF; return;
            }
            if (b->simTime - b->snapTime >= 0.25f) {
                float moved = 0;
                for (int i = 0; i < NP; i++) { float m = Len(b->p[i] - b->snap[i]); if (m > moved) moved = m; b->snap[i] = b->p[i]; }
                b->stillCount = moved < 1.0f ? b->stillCount + 1 : 0;
                b->snapTime = b->simTime;
            }
            if ((b->simTime > 1 && b->stillCount >= 2) || b->simTime > 8) {
                b->state = S_REST;
                Log("'%s': came to rest after %.1f s, %.0f units from where it started, hips %.1f lower, %d steps", b->name, b->simTime,
                    Len(b->p[P_PELVIS] - b->startPelvis), b->startPelvis.y - b->p[P_PELVIS].y, b->steps);
            }
        }
        WritePose(b);
        *(int*)(skin + 0xb4) = 0;
        return;
    }
    }
}
