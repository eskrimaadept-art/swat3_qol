// Ragdolls for the dead, on Jolt Physics (third_party/JoltPhysics, MIT). Off unless [Ragdoll] Deaths=1.
// When someone dies their body becomes 15 solid parts with jointed limbs. The game goes on playing
// its own death animation underneath: for a moment the joints' muscles and a guiding hand follow it,
// then both fade and gravity, the walls and later bullets have the body to themselves. Only what is
// seen changes: the game still thinks the body lies where its own animation put it.
#include "qol.h"
#include "hooks.h"
#include <math.h>
#include <stdio.h>
#include <stdarg.h>

namespace doll { int g_on; }

#if !__has_include(<Jolt/Jolt.h>)
namespace doll { void Init() {} void Frame() {} void Tune(const char*) {} }
#else
#undef min
#undef max
#include <Jolt/Jolt.h>
#include <Jolt/RegisterTypes.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/QuickSort.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/GroupFilterTable.h>
#include <Jolt/Physics/Constraints/SwingTwistConstraint.h>
#include <Jolt/Physics/Constraints/HingeConstraint.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyLock.h>

namespace doll {
using namespace JPH;

static float g_time = 1.4f, g_guide = 0.5f, g_push = 1, g_tone = 1, g_topple = 7;       // seconds the muscles last, the guiding lasts; bullets; muscles; tipping over
static float g_react = 1;                       // how long they stay up first, 1 = as made
static const float kM = 0.0254f;                // the game measures in inches, the physics in metres
static const float kPi = 3.14159265f, kDeg = kPi / 180;

template <class T> static T& At(const void* p, int o) { return *(T*)((uint8_t*)p + o); }
struct P3 { float x, y, z; };
struct Mat { P3 r[4]; };                        // a point goes p.x*r[0] + p.y*r[1] + p.z*r[2] + r[3], as in the game
static Vec3 J(const P3& p) { return Vec3(p.x, p.y, p.z); }
static P3 G(Vec3Arg v) { return {v.GetX(), v.GetY(), v.GetZ()}; }
static Vec3 Unit(Vec3Arg v, Vec3Arg other) { float l = v.Length(); return l > 1e-5f ? v / l : Vec3(other); }
static float Max(float a, float b) { return a > b ? a : b; }
static float Min(float a, float b) { return a < b ? a : b; }
static double Now() { return *(float*)0x6b044c; }           // the game's clock: stands still in a pause

// ---- the physics world ----------------------------------------------------------------------------
namespace L { enum : ObjectLayer { LEVEL, THING, BODY, N }; }
class BpLayers final : public BroadPhaseLayerInterface {
public:
    uint GetNumBroadPhaseLayers() const override { return 2; }
    BroadPhaseLayer GetBroadPhaseLayer(ObjectLayer l) const override { return BroadPhaseLayer(l == L::LEVEL ? 0 : 1); }
#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    const char* GetBroadPhaseLayerName(BroadPhaseLayer) const override { return ""; }
#endif
};
class BpFilter final : public ObjectVsBroadPhaseLayerFilter {
public:
    bool ShouldCollide(ObjectLayer a, BroadPhaseLayer b) const override { return a == L::BODY || b == BroadPhaseLayer(1); }
};
class PairFilter final : public ObjectLayerPairFilter {
public:
    bool ShouldCollide(ObjectLayer a, ObjectLayer b) const override { return a == L::BODY || b == L::BODY; }
};
static BpLayers* g_bpl; static BpFilter* g_bpf; static PairFilter* g_opf;
static PhysicsSystem* g_sys; static TempAllocator* g_temp; static JobSystem* g_jobs;
static BodyInterface& BI() { return g_sys->GetBodyInterfaceNoLock(); }

static void TraceOut(const char* fmt, ...) { char s[300]; va_list a; va_start(a, fmt); _vsnprintf(s, 299, fmt, a); va_end(a); s[299] = 0; Log("jolt: %s", s); }
static void StartPhysics() {
    if (g_sys) return;
    RegisterDefaultAllocator();
    Trace = TraceOut;
    Factory::sInstance = new Factory();
    RegisterTypes();
    g_bpl = new BpLayers; g_bpf = new BpFilter; g_opf = new PairFilter;
    g_temp = new TempAllocatorImplWithMallocFallback(4 * 1024 * 1024);
    g_jobs = new JobSystemSingleThreaded(cMaxPhysicsJobs);
    g_sys = new PhysicsSystem();
    g_sys->Init(8192, 0, 8192, 4096, *g_bpl, *g_bpf, *g_opf);
    g_sys->SetGravity(Vec3(0, -9.81f, 0));
    PhysicsSettings s = g_sys->GetPhysicsSettings();
    s.mNumVelocitySteps = 12; s.mNumPositionSteps = 4;
    s.mPointVelocitySleepThreshold = 0.06f;
    g_sys->SetPhysicsSettings(s);
}

// ---- the level ----------------------------------------------------------------------------------------
// The game keeps it as a tree of planes that ends in cells, each solid or empty. A solid cell is what
// is left of space after all the planes above it: a convex block, which is just what the physics wants.
// Blocks are made around a body when it starts to fall.
struct World { uint8_t* obj; uint8_t* nodes; uint8_t* planes; int root; int surfaces; };
static World g_w;
static const int kSolid = 0x9a;                 // the kinds of cell the game's own line test for bodies stops at

struct Poly { std::vector<std::vector<Vec3>> faces; };        // in game units
static void ClipBox(Poly& p, Vec3Arg lo, Vec3Arg hi) {
    Vec3 c[8]; for (int i = 0; i < 8; i++) c[i] = Vec3(i & 1 ? hi.GetX() : lo.GetX(), i & 2 ? hi.GetY() : lo.GetY(), i & 4 ? hi.GetZ() : lo.GetZ());
    static const int f[6][4] = {{0, 1, 3, 2}, {4, 5, 7, 6}, {0, 1, 5, 4}, {2, 3, 7, 6}, {0, 2, 6, 4}, {1, 3, 7, 5}};
    p.faces.clear(); for (auto& q : f) p.faces.push_back({c[q[0]], c[q[1]], c[q[2]], c[q[3]]});
}
static bool Clip(const Poly& in, Poly& out, Vec3Arg n, float d, float side) {      // keeps side * (n.p + d) >= 0
    out.faces.clear(); std::vector<Vec3> cut; bool any = false;
    for (auto& f : in.faces) {
        std::vector<Vec3> g; size_t m = f.size();
        for (size_t i = 0; i < m; i++) {
            Vec3 a = f[i], b = f[(i + 1) % m]; float da = side * (n.Dot(a) + d), db = side * (n.Dot(b) + d);
            if (da > 0.01f) any = true;
            if (da >= -0.005f) g.push_back(a);
            if ((da > 0.005f && db < -0.005f) || (da < -0.005f && db > 0.005f)) { Vec3 x = a + (b - a) * (da / (da - db)); g.push_back(x); cut.push_back(x); }
            else if (fabsf(da) <= 0.005f) cut.push_back(a);
        }
        if (g.size() >= 3) out.faces.push_back(g);
    }
    if (!any) return false;
    if (cut.size() >= 3) {                      // close it: the points on the plane, in order round their middle
        Vec3 mid = Vec3::sZero(); for (auto& c : cut) mid += c; mid /= float(cut.size());
        Vec3 u = n.GetNormalizedPerpendicular(), v = n.Cross(u);
        QuickSort(cut.begin(), cut.end(), [&](const Vec3& a, const Vec3& b) { Vec3 p = a - mid, q = b - mid; return atan2f(p.Dot(v), p.Dot(u)) < atan2f(q.Dot(v), q.Dot(u)); });
        std::vector<Vec3> g; for (auto& c : cut) if (g.empty() || (c - g.back()).LengthSq() > 1e-4f) g.push_back(c);
        while (g.size() > 1 && (g.back() - g[0]).LengthSq() <= 1e-4f) g.pop_back();
        if (g.size() >= 3) out.faces.push_back(g);
    }
    return out.faces.size() >= 4;
}
static RefConst<Shape> Hull(const Poly& p, Vec3Arg from) {
    Array<Vec3> pts;
    for (auto& f : p.faces) for (auto& v : f) {
        Vec3 q = (v - from) * kM; bool have = false;
        for (auto& o : pts) if ((o - q).LengthSq() < 1e-7f) { have = true; break; }
        if (!have) pts.push_back(q);
    }
    if (pts.size() < 4 || pts.size() > 200) return nullptr;
    ConvexHullShapeSettings s(pts, 0.0f); s.SetEmbedded();
    auto r = s.Create();
    return r.HasError() ? RefConst<Shape>() : RefConst<Shape>(r.Get());
}
// Every solid cell that touches the box lo..hi; f is given the planes round it (side, plane)
struct Cut { uint16_t plane; int8_t side; };
template <class F> static bool Cells(const World& w, int node, Array<Cut>& path, Vec3Arg lo, Vec3Arg hi, F& f) {
    const uint16_t* q = (const uint16_t*)(w.nodes + node * 16);
    if (q[0] == 0xffff) return !(q[1] & kSolid) || f(node, path);
    if (path.size() > 400) return true;
    const float* pl = (const float*)(w.planes + q[0] * 16); Vec3 n(pl[0], pl[1], pl[2]);
    Vec3 c = (lo + hi) * 0.5f, h = (hi - lo) * 0.5f; float at = n.Dot(c) + pl[3], r = n.Abs().Dot(h);
    for (int s = 0; s < 2; s++) {
        int8_t side = s ? -1 : 1;
        if (side * at < -r - 0.5f) continue;
        path.push_back({q[0], side});
        bool on = Cells(w, q[2 + s], path, lo, hi, f);
        path.pop_back();
        if (!on) return false;                  // (time is up)
    }
    return true;
}
static bool Carve(const World& w, const Array<Cut>& path, Poly& p) {      // what the planes leave of p; the lowest ones cut most away
    Poly t;
    for (size_t i = path.size(); i-- > 0;) {
        const float* pl = (const float*)(w.planes + path[i].plane * 16);
        if (!Clip(p, t, Vec3(pl[0], pl[1], pl[2]), pl[3], path[i].side)) return false;
        std::swap(p.faces, t.faces);
    }
    return true;
}
static bool TreeOf(uint8_t* o, World* w) {
    if (!Readable(o, 0xb0)) return false;
    *w = {o, At<uint8_t*>(o, 0x94), At<uint8_t*>(o, 0x9c), At<int>(o, 0x74), At<int>(o, 0x8c)};
    return w->root >= 0 && w->root < 0x10000 && Readable(w->nodes, 16) && Readable(w->planes, 16);
}

static Array<BodyID> g_blocks; static uint32_t g_have[65536 / 32];       // cells done
static FILE* g_log;                             // test rig
static double Ms() { LARGE_INTEGER a, f; QueryPerformanceCounter(&a); QueryPerformanceFrequency(&f); return a.QuadPart * 1000.0 / f.QuadPart; }

// Makes the blocks that touch lo..hi; false: stopped after `ms` milliseconds with some still to do
static bool AddLevel(Vec3Arg lo, Vec3Arg hi, float ms = 1e9f) {
    double t0 = Ms(); Array<Cut> path; path.reserve(128);
    auto add = [&](int node, const Array<Cut>& path) {
        if (g_have[node >> 5] >> (node & 31) & 1) return true;
        g_have[node >> 5] |= 1u << (node & 31);
        if (g_blocks.size() > 7000) return true;
        Vec3 mid = (lo + hi) * 0.5f; mid = Vec3(floorf(mid.GetX()), floorf(mid.GetY()), floorf(mid.GetZ()));
        Poly p; ClipBox(p, mid - Vec3::sReplicate(3000), mid + Vec3::sReplicate(3000));        // (cells at the edge of the world go on for ever)
        if (Carve(g_w, path, p)) if (RefConst<Shape> s = Hull(p, mid)) {
            BodyCreationSettings c(s, RVec3(mid * kM), Quat::sIdentity(), EMotionType::Static, L::LEVEL); c.mFriction = 0.8f;
            g_blocks.push_back(BI().CreateAndAddBody(c, EActivation::DontActivate));
        }
        return Ms() - t0 < ms;
    };
    return Cells(g_w, g_w.root, path, lo, hi, add);
}

// ---- doors, drawers and other things that move ---------------------------------------------------------
struct Thing { uint8_t* ent; uint8_t* brush; BodyID id; Vec3 pivot; bool in, seen; };
static Array<Thing> g_things;
static uint8_t* Entities(int* n, bool* host) {   // the list of everything in the mission
    uint8_t* e = QolEngine(); if (!e || !Readable(e, 0x500)) return nullptr;
    uint8_t* l = At<uint8_t*>(e, 0x4d8); *host = l != nullptr;
    if (l) l += 0x403c; else { l = At<uint8_t*>(e, 0x4d4); if (!l) return nullptr; l += 0x4098; }
    if (!Readable(l, 0x4008)) return nullptr;
    *n = At<int>(l, 0x4004);
    return *n > 0 && *n <= 0x1000 ? l + 4 : nullptr;
}
static Quat Turn(const Mat& m) { return Mat44(Vec4(J(m.r[0]), 0), Vec4(J(m.r[1]), 0), Vec4(J(m.r[2]), 0), Vec4(0, 0, 0, 1)).GetQuaternion().Normalized(); }
static Vec3 Through(const Mat& m, Vec3Arg p) { return J(m.r[0]) * p.GetX() + J(m.r[1]) * p.GetY() + J(m.r[2]) * p.GetZ() + J(m.r[3]); }

static void MoveThings(float dt, int fresh = 10000) {       // fresh: how many new ones to take in at most
    for (auto& t : g_things) t.seen = false;
    int n; bool host; uint8_t** list = (uint8_t**)Entities(&n, &host);
    uint8_t* e = QolEngine(); uint8_t* lv = e ? At<uint8_t*>(e, 0x4f4) : nullptr;
    if (!list || !lv) return;
    uint8_t** brushes = At<uint8_t**>(lv, 0x34); int nb = At<int>(lv, 0x38);
    if (nb < 1 || nb > 4096 || !Readable(brushes, nb * 4)) return;
    for (int i = 0; i < n; i++) {
        uint8_t* w = list[i]; if (!w || !Readable(w, 0x38)) continue;
        uint8_t* o = At<uint8_t*>(w, 0x34); if (!o || !Readable(o, 0x338)) continue;
        if (At<uintptr_t>((void*)At<uintptr_t>(o, 0), 0xa8) != 0x5f0130 || o[0x334] != 2) continue;
        int idx = At<int>(o, 0x2bc) - 1; if (idx < 1 || idx >= nb) continue;
        uint8_t* b = brushes[idx]; if (!Readable(b, 0x164)) continue;
        Thing* t = nullptr; for (auto& a : g_things) if (a.ent == o && a.brush == b) t = &a;
        if (!t) {
            if (fresh-- <= 0) continue;
            Thing a = {o, b, BodyID(), J(At<P3>(b, 0x158)), false, true};
            World wo; StaticCompoundShapeSettings cs; cs.SetEmbedded(); int parts = 0;
            if (TreeOf(b, &wo)) {
                Vec3 lo = J(At<P3>(b, 0xb4)), hi = J(At<P3>(b, 0xc0));
                Array<Cut> path;
                auto add = [&](int, const Array<Cut>& path) {
                    Poly p; ClipBox(p, lo - Vec3::sReplicate(2), hi + Vec3::sReplicate(2));
                    if (Carve(wo, path, p)) if (RefConst<Shape> s = Hull(p, a.pivot)) { cs.AddShape(Vec3::sZero(), Quat::sIdentity(), s); parts++; }
                    return true;
                };
                Cells(wo, wo.root, path, lo, hi, add);
            }
            if (parts) {
                auto r = cs.Create();
                if (!r.HasError()) { BodyCreationSettings c(r.Get(), RVec3::sZero(), Quat::sIdentity(), EMotionType::Kinematic, L::THING); c.mFriction = 0.6f; if (Body* bd = BI().CreateBody(c)) a.id = bd->GetID(); }
            }
            g_things.push_back(a); t = &g_things.back();
        }
        t->seen = true;
        if (t->id.IsInvalid()) continue;
        bool on = o[0x210] != 0;
        const Mat& m = At<Mat>(b, 0xf4); RVec3 at(Through(m, t->pivot) * kM); Quat q = Turn(m);
        if (on && !t->in) { BI().SetPositionAndRotation(t->id, at, q, EActivation::DontActivate); BI().AddBody(t->id, EActivation::DontActivate); t->in = true; }
        else if (!on && t->in) { AABox r = BI().GetTransformedShape(t->id).GetWorldSpaceBounds(); r.ExpandBy(Vec3::sReplicate(0.1f)); BI().RemoveBody(t->id); BI().ActivateBodiesInAABox(r, {}, {}); t->in = false; }
        else if (on) {
            RVec3 p0; Quat q0; BI().GetPositionAndRotation(t->id, p0, q0);
            if (!p0.IsClose(at, 1e-7f) || !(q0.IsClose(q, 1e-7f) || q0.IsClose(-q, 1e-7f))) {
                AABox r = BI().GetTransformedShape(t->id).GetWorldSpaceBounds(); r.ExpandBy(Vec3::sReplicate(0.1f));
                BI().ActivateBodiesInAABox(r, {}, SpecifiedObjectLayerFilter(L::BODY));
                BI().MoveKinematic(t->id, at, q, dt > 0.002f ? dt : 0.002f);
            } else if (BI().IsActive(t->id)) { BI().SetLinearAndAngularVelocity(t->id, Vec3::sZero(), Vec3::sZero()); }
        }
    }
    for (size_t i = 0; i < g_things.size();) {
        Thing& t = g_things[i];
        if (t.seen) { i++; continue; }
        if (!t.id.IsInvalid()) { if (t.in) BI().RemoveBody(t.id); BI().DestroyBody(t.id); }
        t = g_things.back(); g_things.pop_back();
    }
}

// ---- a body ---------------------------------------------------------------------------------------------
enum Bn { B_PELVIS, B_SPINE, B_SPINE1, B_SPINE2, B_NECK, B_HEAD, B_LUARM, B_LFARM, B_LHAND, B_RUARM, B_RFARM, B_RHAND,
          B_LTHIGH, B_LCALF, B_LFOOT, B_LTOE, B_RTHIGH, B_RCALF, B_RFOOT, B_RTOE, B_COUNT };
static const char* const kBones[B_COUNT] = {"Biped Pelvis", "Biped Spine", "Biped Spine1", "Biped Spine2", "Biped Neck", "Biped Head",
    "Biped L UpperArm", "Biped L Forearm", "Biped L Hand", "Biped R UpperArm", "Biped R Forearm", "Biped R Hand",
    "Biped L Thigh", "Biped L Calf", "Biped L Foot", "Biped L Toe0", "Biped R Thigh", "Biped R Calf", "Biped R Foot", "Biped R Toe0"};
enum Part { HIPS, CHEST, HEAD, LUPPER, LFORE, LHAND, RUPPER, RFORE, RHAND, LTHIGH, LCALF, LFOOT, RTHIGH, RCALF, RFOOT, PARTS };
//                             hips chest head  arm: upper, fore, hand      leg: thigh, calf, foot
static const int kParent[PARTS] = {-1, HIPS, CHEST, CHEST, LUPPER, LFORE, CHEST, RUPPER, RFORE, HIPS, LTHIGH, LCALF, HIPS, RTHIGH, RCALF};
static const int kLead[PARTS] = {B_PELVIS, B_SPINE2, B_HEAD, B_LUARM, B_LFARM, B_LHAND, B_RUARM, B_RFARM, B_RHAND, B_LTHIGH, B_LCALF, B_LFOOT, B_RTHIGH, B_RCALF, B_RFOOT};
static const float kMass[PARTS] = {14, 26, 5.5f, 2.6f, 1.8f, 0.8f, 2.6f, 1.8f, 0.8f, 9, 4.2f, 1.6f, 9, 4.2f, 1.6f};
static const float kTorque[PARTS] = {0, 140, 26, 38, 22, 7, 38, 22, 7, 150, 95, 26, 150, 95, 26};     // N m, a strong adult
static const int kMaxBones = 64;

struct Doll {
    uint8_t *skel, *ch; char name[33];
    int state;                                  // 0 dying, 1 physics, 2 left to the game
    bool seen, lying;
    double born, start, last;
    int nb, bi[B_COUNT], part[kMaxBones];
    Mat w0[kMaxBones], anim[kMaxBones], prev[kMaxBones]; double animT, prevT; int looks;      // the pose at the start, the game's now, and the one before
    BodyID id[PARTS]; Vec3 org[PARTS]; Ref<TwoBodyConstraint> joint[PARTS]; Vec3 hinge[PARTS]; Quat loose[PARTS]; float bent[PARTS]; Vec3 front;
    Quat q[PARTS]; Vec3 p[PARTS]; bool posed;     // where the parts are
    Ref<GroupFilterTable> groups;
    bool slack, asleep; int hits, tick; Vec3 pushed;
    // the moment before the fall: hit, they stagger and reach for the wound
    float react; bool chosen, stands; int kind, wound; Vec3 at; bool hand[2]; Vec3 way; float hunch, sink, writhe, seed; Vec3 cu, cl, cf;
    Vec3 foot[2], from[2], to[2]; float stand, floor_, turned[2]; int swing, bad, steps; float swingAt, swingFor, off, flail; Vec3 offDir; float gasp; bool told;
};
static Array<Doll*> g_dolls;
static int g_group;
typedef void(__fastcall* FkFn)(uint8_t* skel);
static FkFn g_fk = (FkFn)0x573bb0;              // what the skin update calls: the steps' version or the game's own
static bool g_inFk;

// (alone, the game runs as host and client in one, with a copy of everybody in each list: rounds hit the host's, the
// client's is the one you see. They stand in the same place, and nobody else can be that close.)
struct Shot { uint8_t* ch; double t; Vec3 at, dir; bool used; Vec3 feet; bool alive; };
static Shot g_shots[32]; static int g_shot;
static bool Mine(const Shot& s, const Doll* d) {
    if (s.alive && s.t > d->born + 0.15) return false;           // that was for somebody standing over this body
    return s.ch == d->ch || (J(At<P3>(d->ch, 0x1c)) - s.feet).LengthSq() < 12 * 12;
}

static Vec3 Bp(const Doll* d, const Mat* w, int b) { return J(w[d->bi[b]].r[3]); }
static Vec3 Bx(const Doll* d, const Mat* w, int b) { return Unit(J(w[d->bi[b]].r[0]), Vec3::sAxisY()); }

static bool Prepare(Doll* d) {
    d->nb = At<int>(d->skel, 0x54); uint8_t* bones = At<uint8_t*>(d->skel, 0x50);
    if (d->nb < 1 || d->nb > kMaxBones || !Readable(bones, d->nb * 0x94)) { Log("ragdoll: %s has an unusual skeleton (%d bones)", d->name, d->nb); return false; }
    for (int k = 0; k < B_COUNT; k++) {
        d->bi[k] = -1;
        for (int i = 0; i < d->nb && d->bi[k] < 0; i++) if (!_strnicmp((char*)bones + i * 0x94, kBones[k], 20)) d->bi[k] = i;
        if (d->bi[k] < 0) { Log("ragdoll: %s has no '%s'", d->name, kBones[k]); return false; }
    }
    // each bone goes with a part; those without one of their own go with their parent
    for (int i = 0; i < d->nb; i++) {
        int par = At<uint16_t>(bones, i * 0x94 + 0x14); d->part[i] = par < i ? d->part[par] : HIPS;
        for (int k = 0; k < PARTS; k++) if (d->bi[kLead[k]] == i) d->part[i] = k;
        if (i == d->bi[B_SPINE1] || i == d->bi[B_NECK]) d->part[i] = CHEST;
    }
    return true;
}
static void ReadPose(Doll* d) {                 // the game's pose now
    int flag = At<int>(d->skel, 0x88);
    g_inFk = true; g_fk(d->skel); g_inFk = false;
    At<int>(d->skel, 0x88) = flag;
    uint8_t* bones = At<uint8_t*>(d->skel, 0x50);
    double t = Now();
    if (t > d->animT) { memcpy(d->prev, d->anim, sizeof(Mat) * d->nb); d->prevT = d->animT; d->looks++; }
    for (int i = 0; i < d->nb; i++) d->anim[i] = At<Mat>(bones, i * 0x94 + 0x18);
    d->animT = t;
}
static Quat Since(const Mat& a, const Mat& b) { // the turn from pose a to pose b
    Vec3 c[3]; float e[3][3] = {};
    for (int k = 0; k < 3; k++) {
        const float* x = &a.r[k].x; const float* y = &b.r[k].x;
        for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) e[j][i] += y[i] * x[j];
    }
    for (int j = 0; j < 3; j++) c[j] = Vec3(e[j][0], e[j][1], e[j][2]);
    c[0] = Unit(c[0], Vec3::sAxisX()); c[1] = Unit(c[1] - c[0] * c[0].Dot(c[1]), c[0].GetNormalizedPerpendicular()); c[2] = c[0].Cross(c[1]);
    return Mat44(Vec4(c[0], 0), Vec4(c[1], 0), Vec4(c[2], 0), Vec4(0, 0, 0, 1)).GetQuaternion().Normalized();
}

static RefConst<Shape> Limb(Vec3Arg a, Vec3Arg b, float r, Vec3Arg from) {       // from a to b, round ends included
    Vec3 d = b - a; float l = d.Length(); Vec3 u = Unit(d, Vec3::sAxisY());
    float half = 0.5f * l - r; if (half < 0.2f) half = 0.2f;
    return new RotatedTranslatedShape(((a + b) * 0.5f - from) * kM, Quat::sFromTo(Vec3::sAxisY(), u), new CapsuleShape(half * kM, r * kM));
}

static void Drop(Doll* d) {
    for (auto& j : d->joint) if (j) { g_sys->RemoveConstraint(j); j = nullptr; }
    for (auto& i : d->id) if (!i.IsInvalid()) { BI().RemoveBody(i); BI().DestroyBody(i); i = BodyID(); }
    d->groups = nullptr;
}

static bool Start(Doll* d) {
    memcpy(d->w0, d->anim, sizeof(Mat) * d->nb);
    const Mat* w = d->w0;
    Vec3 pel = Bp(d, w, B_PELVIS), neck = Bp(d, w, B_NECK), head = Bp(d, w, B_HEAD), waist = Bp(d, w, B_SPINE1);
    Vec3 up = Unit(neck - pel, Vec3::sAxisY());
    Vec3 left = Bp(d, w, B_LTHIGH) - Bp(d, w, B_RTHIGH); left = Unit(left - up * left.Dot(up), up.GetNormalizedPerpendicular());
    Vec3 front = up.Cross(left);
    Vec3 toes = (Bp(d, w, B_LTOE) - Bp(d, w, B_LFOOT)) + (Bp(d, w, B_RTOE) - Bp(d, w, B_RFOOT));
    // (the skeleton is a mirror image or not, the same way for everybody: the feet show which)
    if (toes.Dot(front) < 0) front = -front;

    Vec3 lo = Vec3::sMin(pel, head) - Vec3(90, 200, 90), hi = Vec3::sMax(pel, head) + Vec3(90, 20, 90);
    double t0 = Ms(); int made = -(int)g_blocks.size(); AddLevel(lo, hi); made += (int)g_blocks.size(); double t1 = Ms();

    RefConst<Shape> shape[PARTS];
    Vec3 hipL = Bp(d, w, B_LTHIGH), hipR = Bp(d, w, B_RTHIGH), shL = Bp(d, w, B_LUARM), shR = Bp(d, w, B_RUARM);
    d->org[HIPS] = (hipL + hipR) * 0.5f + up * 1.5f;
    shape[HIPS] = Limb(d->org[HIPS] + left * 7.2f, d->org[HIPS] - left * 7.2f, 4.6f, d->org[HIPS]);
    Vec3 cu = Unit(neck - waist, up), cl = shL - shR; cl = Unit(cl - cu * cl.Dot(cu), left); Vec3 cf = cu.Cross(cl); if (cf.Dot(front) < 0) cf = -cf;
    float ch = (neck - waist).Length() * 0.5f + 1.2f;
    d->org[CHEST] = (neck + waist) * 0.5f;
    Vec3 cr = cl.Cross(cu);                     // right-handed axes for the box
    shape[CHEST] = new RotatedTranslatedShape(Vec3::sZero(), Mat44(Vec4(cl, 0), Vec4(cu, 0), Vec4(cr, 0), Vec4(0, 0, 0, 1)).GetQuaternion().Normalized(),
        new BoxShape(Vec3(6.6f, ch, 4.6f) * kM, 2.0f * kM));
    Vec3 hx = Bx(d, w, B_HEAD);
    d->org[HEAD] = head + hx * 3.5f;
    shape[HEAD] = Limb(head - hx * 1.0f, head + hx * 8.2f, 3.7f, d->org[HEAD]);
    struct { int part, bone; float ra, rb, rc; } limbs[4] = {{LUPPER, B_LUARM, 2.1f, 1.8f, 1.5f}, {RUPPER, B_RUARM, 2.1f, 1.8f, 1.5f}, {LTHIGH, B_LTHIGH, 3.1f, 2.4f, 1.7f}, {RTHIGH, B_RTHIGH, 3.1f, 2.4f, 1.7f}};
    for (auto& l : limbs) {
        Vec3 a = Bp(d, w, l.bone), b = Bp(d, w, l.bone + 1), c = Bp(d, w, l.bone + 2); bool arm = l.part == LUPPER || l.part == RUPPER;
        d->org[l.part] = (a + b) * 0.5f; shape[l.part] = Limb(a, b, l.ra, d->org[l.part]);
        d->org[l.part + 1] = (b + c) * 0.5f; shape[l.part + 1] = Limb(b, c, l.rb, d->org[l.part + 1]);
        Vec3 e;
        if (arm) { e = c + Bx(d, w, l.bone + 2) * 6.0f; d->org[l.part + 2] = (c + e) * 0.5f; shape[l.part + 2] = Limb(c, e, l.rc, d->org[l.part + 2]); }
        else {                                  // the sole: from under the ankle to the tip of the toes
            Vec3 toe = Bp(d, w, l.bone + 3), dn = Unit(c - b, -up), fw = toe - c; fw = Unit(fw - dn * fw.Dot(dn), front);
            Vec3 h = c + dn * 1.6f - fw * 2.2f; e = toe + fw * 2.5f; e += dn * ((h - e).Dot(dn));
            d->org[l.part + 2] = (h + e) * 0.5f; shape[l.part + 2] = Limb(h, e, l.rc, d->org[l.part + 2]);
        }
    }

    // how everything is moving as it starts
    float dt = d->looks > 1 ? float(d->animT - d->prevT) : 0; bool moving = dt > 0.002f && dt < 0.2f;
    d->groups = new GroupFilterTable(PARTS);
    int group = ++g_group;
    for (int i = 0; i < PARTS; i++) {
        BodyCreationSettings c(shape[i], RVec3(d->org[i] * kM), Quat::sIdentity(), EMotionType::Dynamic, L::BODY);
        c.mOverrideMassProperties = EOverrideMassProperties::CalculateInertia; c.mMassPropertiesOverride.mMass = kMass[i];
        c.mInertiaMultiplier = i == HIPS || i == CHEST ? 1.3f : 2.2f;      // (light ends on heavy bodies shake otherwise)
        c.mFriction = 0.75f; c.mRestitution = 0; c.mLinearDamping = 0.08f; c.mAngularDamping = 0.6f;
        c.mMaxLinearVelocity = 15; c.mMaxAngularVelocity = 18; c.mMotionQuality = EMotionQuality::LinearCast;
        c.mCollisionGroup = CollisionGroup(d->groups, group, i);
        if (moving) {
            int b = d->bi[kLead[i]]; Quat dq = Since(d->prev[b], d->anim[b]); Vec3 ax; float an; dq.GetAxisAngle(ax, an); if (an > kPi) an -= 2 * kPi;
            Vec3 v = (J(d->anim[b].r[3]) - J(d->prev[b].r[3])) * (kM / dt), om = ax * (an / dt);
            v += om.Cross((d->org[i] - J(d->anim[b].r[3])) * kM);
            float l = v.Length(); if (l > 4) v *= 4 / l; l = om.Length(); if (l > 8) om *= 8 / l;
            c.mLinearVelocity = v; c.mAngularVelocity = om;
        }
        Body* b = BI().CreateBody(c);
        if (!b) { Drop(d); Log("ragdoll: no room for %s", d->name); return false; }
        d->id[i] = b->GetID(); d->q[i] = Quat::sIdentity(); d->p[i] = d->org[i];
    }
    // parts that touch as they start pass through each other
    for (int i = 0; i < PARTS; i++) for (int j = i + 1; j < PARTS; j++) {
        bool near_ = kParent[j] == i || kParent[i] == j || (kParent[i] == kParent[j]) || (kParent[j] >= 0 && kParent[kParent[j]] == i && i != CHEST);
        AABox a = BI().GetTransformedShape(d->id[i]).GetWorldSpaceBounds(), b = BI().GetTransformedShape(d->id[j]).GetWorldSpaceBounds();
        if (near_ || (a.Overlaps(b) && !(i <= CHEST && (j == LFORE || j == RFORE)))) d->groups->DisableCollision(i, j);
    }

    auto swing = [&](int i, Vec3Arg at, Vec3Arg middle, Vec3Arg now, Vec3Arg plane, float inPlane, float across, float twist) {
        SwingTwistConstraintSettings s; s.SetEmbedded();
        Vec3 m = Unit(middle, up), n = Unit(now, m), pl = Unit(plane - m * plane.Dot(m), m.GetNormalizedPerpendicular());
        s.mPosition1 = s.mPosition2 = RVec3(at * kM);
        s.mTwistAxis1 = m; s.mPlaneAxis1 = pl; s.mTwistAxis2 = n; s.mPlaneAxis2 = Quat::sFromTo(m, n) * pl;
        s.mPlaneAxis2 = Unit(s.mPlaneAxis2 - n * n.Dot(s.mPlaneAxis2), n.GetNormalizedPerpendicular());
        float have = acosf(Clamp(m.Dot(n), -1.0f, 1.0f)) + 6 * kDeg;      // whoever starts beyond a limit keeps that much
        s.mPlaneHalfConeAngle = Min(Max(inPlane * kDeg, have), 3.1f); s.mNormalHalfConeAngle = Min(Max(across * kDeg, have), 3.1f);
        s.mTwistMinAngle = -twist * kDeg; s.mTwistMaxAngle = twist * kDeg;
        s.mSwingMotorSettings = s.mTwistMotorSettings = MotorSettings(5.0f, 1.0f, FLT_MAX, kTorque[i]);
        s.mMaxFrictionTorque = kTorque[i] * 0.02f;
        d->joint[i] = (TwoBodyConstraint*)BI().CreateConstraint(&s, d->id[kParent[i]], d->id[i]);
    };
    auto bend = [&](int i, Vec3Arg at, Vec3Arg upper, Vec3Arg lower, Vec3Arg towards, float most) {      // elbow, knee
        Vec3 a = Unit(upper, up), b = Unit(lower, a), t = Unit(towards - a * towards.Dot(a), a.GetNormalizedPerpendicular()), ax = a.Cross(t);
        float now = atan2f(b.Dot(t), b.Dot(a)); if (now < 0) now = 0;
        HingeConstraintSettings s; s.SetEmbedded();
        s.mPoint1 = s.mPoint2 = RVec3(at * kM); s.mHingeAxis1 = s.mHingeAxis2 = ax; s.mNormalAxis1 = s.mNormalAxis2 = a;
        s.mLimitsMin = -now; s.mLimitsMax = Max(most * kDeg - now, 0.02f);
        s.mMotorSettings = MotorSettings(5.0f, 1.0f, FLT_MAX, kTorque[i]); s.mMaxFrictionTorque = kTorque[i] * 0.02f;
        d->hinge[i] = ax; d->bent[i] = now; d->joint[i] = (TwoBodyConstraint*)BI().CreateConstraint(&s, d->id[kParent[i]], d->id[i]);
    };
    // (bodies must be in the world before they can be joined)
    BodyIDVector ids; for (auto& i : d->id) ids.push_back(i);
    auto st = BI().AddBodiesPrepare(ids.data(), PARTS); BI().AddBodiesFinalize(ids.data(), PARTS, st, EActivation::Activate);

    swing(CHEST, waist, up, cu, front, 38, 26, 28);
    swing(HEAD, neck, cu + cf * 0.1f, hx, cf, 48, 40, 50);
    for (int s = 0; s < 2; s++) {
        bool l = s == 0; Vec3 out = l ? left : -left, cout_ = l ? cl : -cl;
        int A = l ? LUPPER : RUPPER, T = l ? LTHIGH : RTHIGH, ba = l ? B_LUARM : B_RUARM, bt = l ? B_LTHIGH : B_RTHIGH;
        Vec3 sh = Bp(d, w, ba), el = Bp(d, w, ba + 1), wr = Bp(d, w, ba + 2), hp = Bp(d, w, bt), kn = Bp(d, w, bt + 1), an = Bp(d, w, bt + 2), to = Bp(d, w, bt + 3);
        swing(A, sh, cf * 0.6f + cout_ * 0.7f - cu * 0.45f, el - sh, cf, 85, 75, 65);
        bend(A + 1, el, el - sh, wr - el, -J(w[d->bi[ba]].r[1]), 145);
        swing(A + 2, wr, wr - el, Bx(d, w, ba + 2), cu, 55, 35, 55);
        d->loose[T] = Quat::sFromTo(Unit(kn - hp, -up), (front * 0.12f + out * (l ? 0.12f : 0.3f) - up).Normalized());
        swing(T, hp, front * 0.75f + out * 0.12f - up, kn - hp, front, 62, 30, 32);
        bend(T + 1, kn, kn - hp, an - kn, -J(w[d->bi[bt]].r[1]), 140);
        swing(T + 2, an, to - an, to - an, kn - an, 32, 18, 18);
    }
    for (int i = 1; i < PARTS; i++) {
        if (!d->joint[i]) { Drop(d); return false; }
        d->joint[i]->SetNumVelocityStepsOverride(16);
        g_sys->AddConstraint(d->joint[i]);
    }
    d->cu = cu; d->cl = cl; d->cf = cf;
    d->front = front; d->start = d->last = Now(); d->slack = d->asleep = false; d->state = 1; d->posed = true;
    Log("ragdoll: %s falls (%d blocks of the level new, %d in all, %.1f ms; body %.1f ms)", d->name, made, (int)g_blocks.size(), t1 - t0, Ms() - t1);
    return true;
}

// ---- hit, but not down yet ---------------------------------------------------------------------------------
// For a moment they keep their feet: a step or two the way the shot pushed them, bent over, a hand on the wound.
// Head shots, people already low and some others go straight down.
static float Rnd() { static uint32_t x = 2463534242u; x ^= x << 13; x ^= x >> 17; x ^= x << 5; return (x >> 8) / 16777216.0f; }
static float Ease(float k) { k = Clamp(k, 0.0f, 1.0f); return k * k * (3 - 2 * k); }
static float g_force = -1;                      // test rig: this long, for everybody
static bool Ray(Vec3Arg a, Vec3Arg b, float* k) {      // against the level and things, not people
    struct F : ObjectLayerFilter { bool ShouldCollide(ObjectLayer l) const override { return l != L::BODY; } } f;
    RayCastResult r; bool hit = g_sys->GetNarrowPhaseQueryNoLock().CastRay(RRayCast(RVec3(a * kM), (b - a) * kM), r, {}, f);
    *k = hit ? r.mFraction : 1; return hit;
}
enum Kind { GUT, TORSO, LEG, ARM };
static float Wave(float seed, float t) { return 0.5f * sinf(t * 5.1f + seed) + 0.3f * sinf(t * 8.7f + seed * 2.3f) + 0.2f * sinf(t * 13.9f + seed * 3.7f); }      // -1..1, never the same twice
static Quat About(Vec3Arg axis, float deg) { return Quat::sRotation(Unit(axis, Vec3::sAxisY()), deg * kDeg); }
static void React(Doll* d, int part, Vec3Arg at) {
    d->chosen = true; d->react = 0; d->wound = -1; d->swing = -1; d->bad = -1; d->steps = 0; d->off = d->flail = d->gasp = 0; d->swingAt = 0;
    if (g_react <= 0 || d->lying || part == HEAD) return;
    const Mat* w = d->w0; Vec3 fl = Bp(d, w, B_LFOOT), fr = Bp(d, w, B_RFOOT);
    float high = d->org[HIPS].GetY() - Min(fl.GetY(), fr.GetY());
    if (high < 14 || d->cu.GetY() < 0.5f || (g_force < 0 && Rnd() < 0.12f)) return;
    d->stands = high > 26 && d->cu.GetY() > 0.75f && fabsf(fl.GetY() - fr.GetY()) < 9;
    Vec3 o = BI().GetRotation(d->id[part]).Conjugated() * (at - Vec3(BI().GetPosition(d->id[part])) / kM);
    d->kind = part >= LTHIGH ? LEG : part >= LUPPER ? ARM : part == HIPS || o.Dot(d->cu) < -2.5f ? GUT : TORSO;
    if (d->kind == LEG) d->bad = part >= RTHIGH;
    static const float least[4] = {1.5f, 1.0f, 1.3f, 1.3f}, more[4] = {1.3f, 1.1f, 1.1f, 1.0f};      // seconds on their feet, by wound
    d->react = g_force >= 0 ? g_force : (least[d->kind] + more[d->kind] * Rnd()) * (d->stands ? 1 : 0.4f) * g_react;
    d->writhe = (1.8f + 2.2f * Rnd()) * Min(g_react, 1.5f); d->seed = Rnd() * 40;
    static const float bow[4] = {38, 26, 24, 16}; d->hunch = bow[d->kind] + 12 * Rnd();
    d->sink = d->stands ? Max(0.5f, 2.5f + 2 * Rnd() - (d->bent[LCALF] + d->bent[RCALF]) * 2.0f) : 0;       // (some stand with bent knees already)
    // where the wound is on the part, on the side a hand can get to
    if (part == CHEST || part == HIPS) o = d->cl * Clamp(o.Dot(d->cl), -5.0f, 5.0f) + d->cu * Clamp(o.Dot(d->cu), part == CHEST ? -7.0f : -1.0f, part == CHEST ? 8.0f : 4.0f) + d->cf * 5.8f;
    else {
        int b = d->bi[kLead[part]]; Vec3 ax = Unit(d->org[part] - J(w[b].r[3]), -d->cu); float al = Clamp(o.Dot(ax), -4.0f, 4.0f);
        o = ax * al + Unit(d->cf - ax * ax.Dot(d->cf), d->cf) * 3.2f;
    }
    d->at = o; d->wound = part; d->hand[0] = d->hand[1] = false;
    if (d->kind == ARM) d->hand[part < RUPPER] = true;
    else if (d->kind == LEG) { if (part == LTHIGH || part == RTHIGH) d->hand[part == RTHIGH] = true; }        // lower down is out of reach
    else if (d->kind == GUT) d->hand[0] = d->hand[1] = true;
    else { d->hand[o.Dot(d->cl) < 0 ? 0 : 1] = true; if (Rnd() < 0.4f) d->hand[0] = d->hand[1] = true; }
    d->way = Unit(Vec3(d->pushed.GetX(), 0, d->pushed.GetZ()), Unit(Vec3(-d->front.GetX(), 0, -d->front.GetZ()), Vec3::sAxisX()));
    d->foot[0] = d->from[0] = d->to[0] = fl; d->foot[1] = d->from[1] = d->to[1] = fr; d->turned[0] = d->turned[1] = 0;
    d->floor_ = (fl.GetY() + fr.GetY()) * 0.5f; d->stand = d->org[HIPS].GetY() - d->floor_;
    // the shot shoves the whole of them: what the legs then have to catch
    if (d->stands) { float v = (d->kind == LEG ? 0.7f : 1.2f) + 0.8f * Rnd(); for (int i = 0; i < LTHIGH; i++) BI().AddLinearVelocity(d->id[i], d->way * (v * Min(g_push, 1.5f))); }
    if (g_rig) Log("ragdoll: %s hit in part %d, kind %d, stays up %.2f s, writhes %.1f, hands %d%d", d->name, part, d->kind, d->react, d->writhe, d->hand[0], d->hand[1]);
}
static Vec3 Flat(Vec3Arg v) { return Vec3(v.GetX(), 0, v.GetZ()); }
static float Heading(const Doll* d) {           // how far the hips have turned round since the start
    Vec3 a = Flat(d->front), b = Flat(BI().GetRotation(d->id[HIPS]) * d->front); return atan2f(b.GetX() * a.GetZ() - b.GetZ() * a.GetX(), a.Dot(b));
}
// Keeping their feet. Where the weight is heading (its place, and its speed times the time a body of that height
// takes to topple) must stay over the feet; when it does not, a foot goes there. They are down when no step helps.
static void Balance(Doll* d, float up_, float dt, Vec3* com, Vec3* vel) {
    Vec3 c = Vec3::sZero(), v = Vec3::sZero(); float m = 0;
    for (int i = 0; i < PARTS; i++) { c += Vec3(BI().GetCenterOfMassPosition(d->id[i])) * kMass[i]; v += BI().GetLinearVelocity(d->id[i]) * kMass[i]; m += kMass[i]; }
    c = c / m / kM; v = v / m; *com = c; *vel = v;
    float turn = Heading(d); Vec3 left = Quat::sRotation(Vec3::sAxisY(), turn) * Unit(Flat(d->cl), d->cl);
    Vec3 cp = Flat(c + v / kM * sqrtf(Max(c.GetY() - d->floor_, 12) * kM / 9.81f));
    if (d->swing >= 0) {                        // a foot on its way
        int s = d->swing; float k = (up_ - d->swingAt) / d->swingFor;
        d->foot[s] = d->from[s] + (d->to[s] - d->from[s]) * Ease(k) + Vec3(0, 4.0f * sinf(Clamp(k, 0.0f, 1.0f) * kPi), 0);
        if (k >= 1) { d->foot[s] = d->to[s]; d->swing = -1; d->swingAt = up_; d->floor_ = (d->foot[0].GetY() + d->foot[1].GetY()) * 0.5f; }
    }
    Vec3 a = Flat(d->to[0]), b = Flat(d->to[1]), ab = b - a; float f = Clamp((cp - a).Dot(ab) / Max(ab.LengthSq(), 1), 0.0f, 1.0f);
    Vec3 out = cp - (a + ab * f); d->off = out.Length(); d->offDir = Unit(out, d->way);
    if (d->swing >= 0) return;
    Vec3 mid = Flat(c) - (a + b) * 0.5f; float apart = ab.Length();
    bool hop = d->bad >= 0 && up_ - d->swingAt > 0.28f && up_ > 0.3f;       // no weight on a shot leg for long
    if (d->off < 3.5f && mid.Length() < 11 && apart < 26 && !hop) return;
    if (up_ - d->swingAt < 0.04f) return;
    Vec3 dir = d->off > 1 ? d->offDir : Unit(mid, d->way); float side = dir.Dot(left);
    int s = fabsf(side) > 0.75f ? (side > 0 ? 0 : 1) : a.Dot(dir) < b.Dot(dir) ? 0 : 1;
    if (hop && d->off < 8) s = d->steps & 1 ? d->bad : 1 - d->bad;
    Vec3 to = cp + dir * Min(d->off * 0.35f, 5) + left * (s ? -4.6f : 4.6f) + Vec3(Wave(d->seed, up_ * 3), 0, Wave(d->seed + 9, up_ * 3)) * 2.0f;
    Vec3 st = to - Flat(d->foot[s]); float far_ = Min(st.Length(), 25); st = Unit(st, dir);
    float k; Vec3 o = d->foot[s] + Vec3(0, 14, 0); if (Ray(o, o + st * (far_ + 7), &k)) far_ = Max(0, k * (far_ + 7) - 7);
    Vec3 p = o + st * far_; if (!Ray(p, p - Vec3(0, 40, 0), &k) || fabsf(k * 40 - 14) > 12) { far_ = 0; p = o; k = 14 / 40.0f; }
    // (the ankle stays as high over the floor as it was)
    float k0; if (!Ray(o, o - Vec3(0, 40, 0), &k0)) k0 = k;
    d->from[s] = d->foot[s]; d->to[s] = Vec3(p.GetX(), d->foot[s].GetY() + (k0 - k) * 40, p.GetZ()); d->turned[s] = turn;
    d->swing = s; d->swingAt = up_; d->swingFor = s == d->bad ? 0.34f : Clamp(0.32f - d->off * 0.006f, 0.2f, 0.3f); d->steps++;
}
// Turns an upper arm or thigh so that wrist or ankle comes to `to`, the elbow or knee pointing to `pole`
static void Reach(const Doll* d, int U, Vec3Arg root, Vec3Arg to, Vec3Arg pole, Quat* q, float* ang) {
    int b = kLead[U]; Vec3 a0 = Bp(d, d->w0, b + 1) - Bp(d, d->w0, b); float l1 = a0.Length(), l2 = (Bp(d, d->w0, b + 2) - Bp(d, d->w0, b + 1)).Length(); a0 = Unit(a0, Vec3::sAxisY());
    Vec3 v = to - root; float D = Clamp(v.Length(), fabsf(l1 - l2) + 3.0f, l1 + l2 - 0.15f); Vec3 u = Unit(v, a0), side = Unit(pole - u * pole.Dot(u), u.GetNormalizedPerpendicular());
    float c = Clamp((l1 * l1 + D * D - l2 * l2) / (2 * l1 * D), -1.0f, 1.0f); Vec3 a = u * c + side * sqrtf(1 - c * c), f = Unit(u * D - a * l1, a);
    Vec3 t = Unit(-side + a * side.Dot(a), a.GetNormalizedPerpendicular()), h = Unit(a.Cross(t), side), h0 = d->hinge[U + 1]; h0 = Unit(h0 - a0 * h0.Dot(a0), h0);
    auto frame = [](Vec3Arg x, Vec3Arg y) { return Mat44(Vec4(x, 0), Vec4(y, 0), Vec4(x.Cross(y), 0), Vec4(0, 0, 0, 1)).GetQuaternion().Normalized(); };
    *q = (frame(a, h) * frame(a0, h0).Conjugated()).Normalized(); *ang = acosf(Clamp(a.Dot(f), -1.0f, 1.0f));
}
static Vec3 PartAt(const Doll* d, int i, Vec3Arg start) { return Vec3(BI().GetPosition(d->id[i])) / kM + BI().GetRotation(d->id[i]) * (start - d->org[i]); }
static void Lead(const Doll* d, int i, Vec3Arg to, QuatArg turn, float g, float dt, float stiff, float carry) {     // the guiding hand
    Vec3 at(BI().GetPosition(d->id[i])), v = BI().GetLinearVelocity(d->id[i]), om = BI().GetAngularVelocity(d->id[i]);
    Vec3 acc = (to * kM - at) * (90.0f * stiff) - v * (9.0f * sqrtf(stiff)); acc.SetY(acc.GetY() + 9.81f * carry);
    float l = acc.Length(); if (l > 28) acc *= 28 / l;
    Quat dq = turn * BI().GetRotation(d->id[i]).Conjugated(); if (dq.GetW() < 0) dq = -dq;
    Vec3 ax; float an; dq.GetAxisAngle(ax, an);
    Vec3 aa = ax * (an * 90.0f) - om * 12.0f; l = aa.Length(); if (l > 60) aa *= 60 / l;
    BI().SetLinearAndAngularVelocity(d->id[i], v + acc * (g * dt), om + aa * (g * dt));
}

static void Struck(Doll* d, int best, Vec3Arg at, Vec3Arg dir) {
    if (g_push <= 0) return;
    Vec3 flat = Flat(dir); d->pushed = Unit(d->pushed + flat, flat);
    float k = d->hits++ < 6 ? 1.0f : 0.35f;      // (a blast of shot is many small ones)
    float mass = kMass[best]; float j = 26 * g_push * k; if (j > mass * 5) j = mass * 5;
    BI().AddImpulse(d->id[best], dir * j, RVec3(at * kM));
    if (best != CHEST && best != HIPS) BI().AddImpulse(d->id[CHEST], dir * (j * 0.4f));
    d->asleep = false; BI().ActivateBody(d->id[best]);
    float up_ = float(Now() - d->start);
    if (!d->chosen) React(d, best, at);
    else if (up_ > 0.2f && up_ < d->react) {      // hit again: knocked further, and not for long now
        if (best == HEAD || d->hits > 14) d->react = up_;
        else { d->react = Min(d->react, up_ + 0.6f); Vec3 v = Unit(flat, dir) * 0.45f; for (int i = 0; i < LTHIGH; i++) BI().AddLinearVelocity(d->id[i], v); }
    }
    if (g_rig) Log("ragdoll: %s hit in part %d", d->name, best);
}
static void TakeShots(Doll* d) {                // the ones that killed them; after that, Rounds
    for (auto& s : g_shots) {
        if (!Mine(s, d) || s.used || Now() - s.t > 1.0 || s.t > d->start + 0.05) continue;
        s.used = true;
        int best = CHEST; float bd = 1e9f;
        for (int i = 0; i < PARTS; i++) {       // the part closest to the line
            float dist = BI().GetTransformedShape(d->id[i]).GetWorldSpaceBounds().GetSqDistanceTo(s.at * kM) + (Vec3(BI().GetCenterOfMassPosition(d->id[i])) - s.at * kM).LengthSq() * 0.2f;
            if (dist < bd) { bd = dist; best = i; }
        }
        Struck(d, best, s.at, s.dir);
    }
}
// Every round fired. The game looks for a body where its own animation has it; here it is tried against the one you see.
struct Round { double t; Vec3 a, b; };
static Round g_rounds[64]; static int g_nRounds;
static void Rounds() {
    struct F : ObjectLayerFilter { bool ShouldCollide(ObjectLayer l) const override { return l == L::BODY; } } f;
    for (int n = 0; n < g_nRounds; n++) {
        const Round& r = g_rounds[n]; bool twice = false;      // (alone, host and client both work it out)
        for (int m = 0; m < n; m++) if ((g_rounds[m].a - r.a).LengthSq() < 1 && (g_rounds[m].b - r.b).LengthSq() < 4) twice = true;
        if (twice) continue;
        RayCastResult h; if (!g_sys->GetNarrowPhaseQueryNoLock().CastRay(RRayCast(RVec3(r.a * kM), (r.b - r.a) * kM), h, {}, f)) continue;
        for (auto* d : g_dolls) if (d->state == 1 && r.t > d->start + 0.05) for (int i = 0; i < PARTS; i++) if (d->id[i] == h.mBodyID) {
            Vec3 at = r.a + (r.b - r.a) * h.mFraction, dir = Unit(r.b - r.a, Vec3::sAxisX());
            Struck(d, i, at, dir);
            float p[3] = {at.GetX(), at.GetY(), at.GetZ()}, o[3] = {-dir.GetX(), -dir.GetY(), -dir.GetZ()}; gore::Spurt(p, o);
        }
    }
    g_nRounds = 0;
}

static void Muscles(Doll* d, float dt) {
    const float up_ = float(Now() - d->start), t = up_ - d->react; const bool stays = t < 0, reacted = d->react > 0;       // t: since the fall began
    float k = stays ? 1 : g_time > 0 ? 1 - t / g_time : 0;
    if (k > 0) k = k * k * (3 - 2 * k);
    const float idle = 0.012f;                  // a body is never quite without resistance
    const bool spent = reacted ? t > 1.1f + d->writhe : k <= 0;
    if (spent) {
        if (d->slack) return;
        d->slack = true;
        for (int i = 1; i < PARTS; i++) {
            if (d->joint[i]->GetSubType() == EConstraintSubType::Hinge) ((HingeConstraint*)d->joint[i].GetPtr())->SetMotorState(EMotorState::Off);
            else { auto* c = (SwingTwistConstraint*)d->joint[i].GetPtr(); c->SetSwingMotorState(EMotorState::Off); c->SetTwistMotorState(EMotorState::Off); }
        }
        return;
    }
    Quat want[PARTS];
    for (int i = 0; i < PARTS; i++) want[i] = Since(d->w0[d->bi[kLead[i]]], d->anim[d->bi[kLead[i]]]);
    float un = Clamp((t - 0.45f) / 0.4f, 0.0f, 1.0f);            // going down the legs loosen out instead of staying folded
    // hit: what the parts do instead of the game's animation, for as long as there is life in them
    float tone = 1, life = 0; Quat mine[PARTS]; float bends[PARTS] = {}, hold[2] = {}; Vec3 com, vel;
    const Vec3 bowAxis = d->cu.Cross(d->cf);    // turning about it bows forward
    if (reacted) {
        for (auto& q : mine) q = Quat::sIdentity();
        Quat hq = BI().GetRotation(d->id[HIPS]), cq = BI().GetRotation(d->id[CHEST]);
        Vec3 hips = Vec3(BI().GetPosition(d->id[HIPS])) / kM, chest = Vec3(BI().GetPosition(d->id[CHEST])) / kM;
        if (stays && d->stands) {
            Balance(d, up_, dt, &com, &vel);
            float over = acosf(Clamp((cq * d->cu).Dot(d->cu), -1.0f, 1.0f)) / kDeg;
            if (up_ > 0.35f && (d->off > 24 || over > 95 || hips.GetY() - d->floor_ < d->stand * 0.55f)) { d->react = up_; if (g_rig) Log("ragdoll: %s cannot stay up (off %.0f, over %.0f) after %.2f s, %d steps", d->name, d->off, over, up_, d->steps); }
        }
        float s = Min(up_ / Max(d->react, 0.01f), 1.0f), wob = Wave(d->seed, up_), wob2 = Wave(d->seed + 17, up_);
        bool down = !stays && (t > 0.9f || chest.GetY() - d->floor_ < 16);
        life = stays ? 1 : 1 - Clamp((t - 0.5f) / d->writhe, 0.0f, 1.0f);
        d->flail += ((stays ? Clamp((d->off - 3) / 10, 0.0f, 1.0f) : t < 0.7f ? 1.0f : 0.0f) - d->flail) * Min(dt * 9, 1);
        // the back and head
        float bow, lean = 0, twist = 6 * wob2, nod = 16;
        if (!down) {
            bow = d->hunch * Ease(up_ / 0.4f) + 5 * wob;
            if (d->kind == TORSO) bow += -34 * Ease(up_ / 0.12f) * (1 - Ease((up_ - 0.25f) / 0.45f));        // knocked back, then curling over it
            if (d->kind == LEG) lean = d->bad ? 11 : -11;
            if (d->kind == ARM) twist += (d->wound < RUPPER ? -14 : 14) * Ease(up_ / 0.3f);
        } else {                                // on the floor: curled up, a gasp now and then that arches the back, weaker and weaker
            float rate = 0.55f + 0.6f * life; d->gasp += dt * rate; float g = powf(Max(0, sinf(d->gasp * 2 * kPi + d->seed)), 3) * (0.35f + 0.65f * life);
            bow = 34 - 62 * g + 9 * wob; nod = 26 - 60 * g; twist = 26 * Wave(d->seed + 5, up_ * 0.5f) * life;
            for (int i = 0; i < 2; i++) {
                float w1 = Wave(d->seed + i * 11, up_ * 0.55f), pull = 40 + 48 * w1 * life + 20 * g; if (i == d->bad) pull = 14 + 10 * w1;
                int T = i ? RTHIGH : LTHIGH; mine[T] = d->loose[T] * About(bowAxis, -pull); bends[T + 1] = (pull * 1.55f + 12) * kDeg - d->bent[T + 1];
            }
        }
        Quat lean_ = About(d->cf, lean) * About(d->cu, twist) * About(bowAxis, bow); mine[CHEST] = lean_; mine[HEAD] = About(d->cu, 10 * wob) * About(bowAxis, nod);
        // the hand under them: their height, and a weight that wants back over the feet
        if (stays) {
            float turn = d->stands ? Heading(d) : 0; Quat face = Quat::sRotation(Vec3::sAxisY(), turn);
            float weak = Ease((s - 0.55f) / 0.45f), sag = d->sink + 4.5f * weak + (d->swing >= 0 ? 1.2f : 0) + (d->bad >= 0 && d->swing == 1 - d->bad ? 4.5f : 0);
            Vec3 ah;
            if (d->stands) {
                Vec3 mid = Flat(d->to[0] + d->to[1]) * 0.5f, gone = Flat(hips - d->org[HIPS]);
                ah = Flat(mid - com) * (kM * 9) - Flat(vel) * 1.7f;
                float l = ah.Length(); if (l > 5) ah *= 5 / l;
                if (g_rig && s > 0.97f && !d->told) { d->told = true; Log("ragdoll: %s stumbled %.0f, %d steps in %.1f s", d->name, gone.Length(), d->steps, up_); }
                Vec3 roam = Quat::sRotation(Vec3::sAxisY(), 0.9f * wob) * d->way;       // still reeling, until the legs are used to it
                ah += roam * ((1.7f + 1.4f * weak + 0.9f * wob2) * Clamp(1.4f - gone.Length() / 36, 0.0f, 1.0f));
                ah *= 1.7f;                     // (the legs come along as well)
            } else ah = Flat(d->org[HIPS] - hips) * (kM * 40) - Flat(BI().GetLinearVelocity(d->id[HIPS])) * 6;
            float want_ = d->floor_ + d->stand - sag, vy = BI().GetLinearVelocity(d->id[HIPS]).GetY();
            float ay = Clamp((want_ - hips.GetY()) * kM * 170 - vy * 17 + 9.81f * 1.35f, 0.0f, 34.0f);
            auto right = [&](int i, QuatArg to, float k_, float c_) {        // turns a part upright again
                Quat dq = to * BI().GetRotation(d->id[i]).Conjugated(); if (dq.GetW() < 0) dq = -dq; Vec3 ax; float an; dq.GetAxisAngle(ax, an);
                Vec3 aa = ax * (an * k_) - BI().GetAngularVelocity(d->id[i]) * c_; float l = aa.Length(); if (l > 170) aa *= 170 / l; return aa * dt; };
            float firm = up_ < 0.25f ? 0.45f : 1.0f;     // the shot has them for a moment
            BI().AddLinearAndAngularVelocity(d->id[HIPS], (ah + Vec3(0, ay, 0)) * dt, right(HIPS, face * About(bowAxis, bow * 0.25f), 130, 15));
            BI().AddLinearAndAngularVelocity(d->id[CHEST], (ah + Vec3(0, 9.81f * 1.5f, 0)) * dt, right(CHEST, face * lean_, 190 * firm, 17));
            BI().AddLinearVelocity(d->id[HEAD], ah * dt);
            if (d->stands) for (int i = 0; i < 2; i++) {
                int T = i ? RTHIGH : LTHIGH, bt = kLead[T]; Vec3 h0 = Bp(d, d->w0, bt), line = Unit(d->from[i] * 0 + Bp(d, d->w0, bt + 2) - h0, -d->cu), knee = Bp(d, d->w0, bt + 1) - h0; knee -= line * knee.Dot(line);
                Quat stood = Quat::sRotation(Vec3::sAxisY(), d->turned[i]);
                Quat q; float an; Reach(d, T, PartAt(d, HIPS, h0), d->foot[i], face * (knee + d->front * 1.2f), &q, &an);
                mine[T] = hq.Conjugated() * q; bends[T + 1] = an - d->bent[T + 1]; mine[T + 2] = (q * Quat::sRotation(d->hinge[T + 1], bends[T + 1])).Conjugated() * stood;
                // a planted foot stays, a stepping one gets there
                Vec3 ankle = PartAt(d, T + 2, Bp(d, d->w0, bt + 2)), fv = BI().GetLinearVelocity(d->id[T + 2]);
                Vec3 fa = (d->foot[i] - ankle) * (kM * 420) - fv * 30; float l = fa.Length(); if (l > 60) fa *= 60 / l; BI().AddLinearVelocity(d->id[T + 2], fa * dt);
            }
        } else if (!down) {                     // the legs give
            float g = Ease(t / 0.25f);
            for (int T : {LTHIGH, RTHIGH}) { mine[T] = Quat::sIdentity().SLERP(About(bowAxis, -28), g); bends[T + 1] = 75 * kDeg * g - d->bent[T + 1] * g; }
        }
        // the arms: on the wound; the other out for balance, thrown up as they go, then down first to break the fall
        float grab = Ease((up_ - 0.06f) / 0.28f); Vec3 cu = cq * d->cu, cf = cq * d->cf, tip = stays ? d->offDir : Unit(Flat(cu), d->offDir);
        for (int i = 0; i < 2; i++) {
            int A = i ? RUPPER : LUPPER, ba = kLead[A]; Vec3 out = cq * (i ? -d->cl : d->cl), root = PartAt(d, CHEST, Bp(d, d->w0, ba)); Quat q; float an; Vec3 wrist, pole;
            bool hurt = d->kind == ARM && i == (d->wound >= RUPPER), holds = d->hand[i];
            if (holds && d->hand[1 - i] && (d->flail > 0.65f && i == 1)) holds = false;        // one lets go to save them
            if (hurt) { hold[i] = 0; continue; }
            if (holds) {
                Vec3 at = PartAt(d, d->wound, d->org[d->wound] + d->at); if (d->hand[1 - i]) at += out * 1.6f + cu * (i ? 1.5f : -1.5f);
                pole = out * 0.8f - cu * 0.9f - cf * 0.25f; wrist = at - Unit(at - root, cf) * 3.5f; hold[i] = grab;
            } else if (!stays && !down) {       // the floor is coming
                wrist = root + tip * 13 - Vec3(0, 15, 0) + out * 3; pole = out + Vec3(0, 0.5f, 0); hold[i] = 1;
            } else if (stays) {
                float high = -tip.Dot(out) * d->flail, w1 = Wave(d->seed + 23 * i, up_ * 1.7f), w2 = Wave(d->seed + 31 * i + 3, up_ * 1.7f);
                wrist = root + out * (9 + 8 * d->flail + 4 * w1) + Vec3(0, -15 + 15 * d->flail + 9 * high + (3 + 7 * d->flail) * w2, 0) - tip * (7 * d->flail) + cf * (5 + 4 * w1);
                pole = out * 0.5f - Vec3(0, 1, 0) - cf * 0.4f; hold[i] = grab * 0.9f;
            } else {                            // clawing at the floor
                wrist = root + out * (8 + 6 * wob) + cf * (8 + 6 * wob2) - cu * (4 + 8 * wob); pole = out - cu; hold[i] = 0.7f * life;
            }
            Reach(d, A, root, wrist, pole, &q, &an); mine[A] = cq.Conjugated() * q; bends[A + 1] = an - d->bent[A + 1];
        }
        tone = stays ? 1 : down ? 0.08f + 0.85f * life : 0.5f; if (!stays) k = life;
    }
    auto ours = [&](int i) { return reacted ? 1.0f : 0.0f; };
    auto pull = [&](int i) { float f = tone; if (!reacted) return 1.0f; if (i >= LUPPER && i <= RHAND) { int h = i >= RUPPER; f = !stays && t < 0.8f ? 0.8f : tone; f *= 0.12f + 0.88f * hold[h]; }
        else if (i >= LTHIGH) { bool b = d->bad == (i >= RTHIGH); if (!stays && t < 0.6f) f = 0.25f; if (b) f *= 0.45f; } return f; };
    for (int i = 1; i < PARTS; i++) {
        Quat rel = want[kParent[i]].Conjugated() * want[i]; float tq = kTorque[i] * g_tone * (idle + k); const float my = ours(i);
        if (reacted) tq = kTorque[i] * g_tone * (idle + pull(i));
        if (d->joint[i]->GetSubType() == EConstraintSubType::Hinge) {
            auto* c = (HingeConstraint*)d->joint[i].GetPtr();
            float a = 2 * atan2f(rel.GetXYZ().Dot(d->hinge[i]), rel.GetW()); if (a > kPi) a -= 2 * kPi; if (a < -kPi) a += 2 * kPi;
            if (!reacted && (i == LCALF || i == RCALF)) { a += ((i == LCALF ? 22 : 40) * kDeg - d->bent[i] - a) * un; tq *= 1 - 0.55f * un; }
            if (my > 0) { a = bends[i]; }
            c->GetMotorSettings().SetTorqueLimit(tq); c->SetTargetAngle(Clamp(a, c->GetLimitsMin(), c->GetLimitsMax())); c->SetMotorState(EMotorState::Position);
        } else {
            auto* c = (SwingTwistConstraint*)d->joint[i].GetPtr();
            if (!reacted && (i == LTHIGH || i == RTHIGH)) { rel = rel.SLERP(d->loose[i], un).Normalized(); tq *= 1 - 0.5f * un; }
            if (my > 0) { rel = mine[i].Normalized(); }
            c->GetSwingMotorSettings().SetTorqueLimit(tq); c->GetTwistMotorSettings().SetTorqueLimit(tq * 0.6f);
            c->SetSwingMotorState(EMotorState::Position); c->SetTwistMotorState(EMotorState::Position); c->SetTargetOrientationBS(rel);
        }
    }
    // nobody stays balanced on their knees: tip over the way they lean, or were pushed
    float tip = Clamp((t - 0.2f) / 0.25f, 0.0f, 1.0f) * Clamp((1.5f - t) / 0.5f, 0.0f, 1.0f);
    if (tip > 0) {
        Vec3 hips(BI().GetCenterOfMassPosition(d->id[HIPS])), chest(BI().GetCenterOfMassPosition(d->id[CHEST])), head(BI().GetCenterOfMassPosition(d->id[HEAD]));
        Vec3 lean = head - hips; float height = lean.GetY() / Max(lean.Length(), 0.1f); lean.SetY(0);
        Vec3 way = lean * 2.0f + d->pushed * 0.5f + BI().GetRotation(d->id[HIPS]) * d->front * 0.25f; way.SetY(0); way = Unit(way, d->front);
        Vec3 dv = way * (g_topple * tip * dt * Clamp(height * 1.6f, 0.0f, 1.0f));
        BI().AddLinearVelocity(d->id[CHEST], dv); BI().AddLinearVelocity(d->id[HEAD], dv); BI().AddLinearVelocity(d->id[LUPPER], dv); BI().AddLinearVelocity(d->id[RUPPER], dv);
    }
    if (reacted && t > 0.8f && t < 0.5f + d->writhe + 0.6f) {        // propped up on knees and hands is not lying down
        Vec3 hips(BI().GetCenterOfMassPosition(d->id[HIPS])), chest(BI().GetCenterOfMassPosition(d->id[CHEST]));
        if (Max(hips.GetY(), chest.GetY()) / kM - d->floor_ > 11) {
            Vec3 over = Flat(BI().GetRotation(d->id[HIPS]) * d->cl) * (d->seed > 20 ? 1.0f : -1.0f); over = Unit(over, d->way) * (4 * dt);
            BI().AddLinearVelocity(d->id[CHEST], over);
            BI().AddLinearAndAngularVelocity(d->id[HIPS], over, Vec3::sAxisY().Cross(over).NormalizedOr(Vec3::sAxisX()) * (22 * dt)); }
    }
    // the guiding hand: hips and chest are led along the animation's path at first, or kept up while they stagger
    if (reacted) return;
    float g = g_guide > 0 ? 1 - t / g_guide : 0; if (g <= 0) return;
    const int led[2] = {HIPS, CHEST};
    for (int i : led) { int b = d->bi[kLead[i]]; Lead(d, i, J(d->anim[b].r[3]) + want[i] * (d->org[i] - J(d->w0[b].r[3])), want[i], g, dt, 1, 0.8f); }
}

static void Write(Doll* d) {                    // the bones as the parts are now
    uint8_t* bones = At<uint8_t*>(d->skel, 0x50);
    for (int i = 0; i < d->nb; i++) {
        int k = d->part[i]; Mat m = d->w0[i];
        for (int r = 0; r < 3; r++) m.r[r] = G(d->q[k] * J(d->w0[i].r[r]));
        m.r[3] = G(d->p[k] + d->q[k] * (J(d->w0[i].r[3]) - d->org[k]));
        At<Mat>(bones, i * 0x94 + 0x18) = m;
    }
}
static bool ReadBody(Doll* d) {
    for (int i = 0; i < PARTS; i++) {
        RVec3 p; Quat q; BI().GetPositionAndRotation(d->id[i], p, q);
        if (p.IsNaN() || q.IsNaN() || (Vec3(p) / kM - d->org[i]).Length() > 3000) return false;
        d->p[i] = Vec3(p) / kM; d->q[i] = q;
    }
    return true;
}

// ---- who has died ------------------------------------------------------------------------------------------
static bool IsChar(uint8_t* c) { return ((int(__thiscall*)(void*, const char*))0x434780)(c, "Char") != 0; }
static int g_all;                               // test rig: treat everyone but the player as dead
static void Scan() {
    float eye[3]; uint8_t* me = g_all ? tags::Me(eye) : nullptr;
    for (auto* d : g_dolls) d->seen = false;
    uint8_t* e = QolEngine(); int n; bool host; uint8_t** list = (uint8_t**)Entities(&n, &host);
    uint8_t** skels = e ? At<uint8_t**>(e, 0x1b0) : nullptr;
    if (list && skels) for (int i = 0; i < n; i++) {
        uint8_t* w = list[i]; if (!w || !Readable(w, 0x38)) continue;
        uint8_t* c = At<uint8_t*>(w, 0x34); if (!c || !Readable(c, 0xdf4) || (c[0xdf0] != 4 && (!g_all || c == me)) || !IsChar(c)) continue;
        uint8_t* m = At<uint8_t*>(c, 0x2dc); if (!m || !Readable(m, 0x38) || At<int>(m, 0x2c) == -1) continue;
        uint8_t** slot = skels + (At<uint32_t>(m, 0x20) & 0xffff); if (!Readable(slot, 4) || !Readable(*slot, 0xa0)) continue;
        Doll* d = nullptr; for (auto* a : g_dolls) if (a->skel == *slot && a->ch == c) d = a;
        if (!d) {
            if (g_dolls.size() >= 40) continue;
            d = new Doll(); d->pushed = Vec3::sZero(); d->skel = *slot; d->ch = c; memcpy(d->name, w + 0x12, 32); d->born = Now();
            if (!Prepare(d)) d->state = 2;
            g_dolls.push_back(d);
            // someone wounded who dies on the floor is left lying
            if (d->state == 0) {
                ReadPose(d); float low = Min(Bp(d, d->anim, B_LFOOT).GetY(), Bp(d, d->anim, B_RFOOT).GetY()), hips = Bp(d, d->anim, B_PELVIS).GetY() - low, head = Bp(d, d->anim, B_HEAD).GetY() - low;
                d->lying = hips < 9 && head < 13;
                if (g_rig) Log("ragdoll: %s has died%s, hips %.1f head %.1f above the feet", d->name, d->lying ? " lying" : "", hips, head);
            }
        }
        d->seen = true;
    }
    for (size_t i = 0; i < g_dolls.size();) {
        Doll* d = g_dolls[i];
        if (d->seen && (d->state == 2 || (At<int>(d->skel, 0x54) == d->nb))) { i++; continue; }
        Drop(d); delete d; g_dolls[i] = g_dolls.back(); g_dolls.pop_back();
    }
}
static void Clear() {
    for (auto* d : g_dolls) { Drop(d); delete d; } g_dolls.clear();
    for (auto& t : g_things) if (!t.id.IsInvalid()) { if (t.in) BI().RemoveBody(t.id); BI().DestroyBody(t.id); } g_things.clear();
    for (auto& b : g_blocks) if (!b.IsInvalid()) { BI().RemoveBody(b); BI().DestroyBody(b); } g_blocks.clear(); memset(g_have, 0, sizeof(g_have));
}

static double g_last; static float g_costMax;
static int g_watch;                             // test rig: only note what the game's animation does
static int g_away;                              // test rig: the player's team stands behind the player
static void Away() {
    float eye[3]; uint8_t* me = tags::Me(eye); const Vec<tags::CharView>* cs = tags::Chars(nullptr); if (!me || !cs) return;
    float* m = (float*)(*(uint8_t**)(QolRenderer() + 0x7c) + 0x2c); float fx = m[2], fz = m[8], l = sqrtf(fx * fx + fz * fz) + 1e-6f; int i = 0;
    for (auto& c : *cs) if (c.kind == 1 && c.c != me) { i++; P3 p = At<P3>(me, 0x1c); p.x -= fx / l * (20 + 25 * i); p.z -= fz / l * (20 + 25 * i); At<P3>(c.c, 0x1c) = p; }
}
void Frame() {
    if (!g_on) return;
    if (g_away) Away();
    uint8_t* e = QolEngine(); uint8_t* lv = e && Readable(e, 0x500) ? At<uint8_t*>(e, 0x4f4) : nullptr;
    World w = {}; bool ok = lv && Readable(lv, 0x64) && TreeOf(At<uint8_t*>(lv, 0x60), &w);
    if (!ok || memcmp(&w, &g_w, sizeof(w))) { if (g_sys) Clear(); g_w = ok ? w : World(); if (!ok) return; }
    if (!HudSeenRecently()) return;
    double now = Now(); float dt = float(now - g_last);
    if (dt < 0 || dt > 1) { if (dt < 0 && g_sys) Clear(); g_last = now; return; }        // (a new mission starts the clock again)
    if (dt < 0.002f) return;
    g_last = now;
    StartPhysics();
    double t0 = Ms();
    Scan();
    // time to spare: the level round those who are near is made ready, a little each picture
    static int turn; float eye[3];
    if (const Vec<tags::CharView>* cs = tags::Me(eye) ? tags::Chars(nullptr) : nullptr) if (cs->size()) {
        if (++turn >= cs->size()) turn = 0;
        auto& c = (*cs)[turn];
        if (c.state != 4 && c.dist < 900) { Vec3 at = J(At<P3>(c.c, 0x1c)); AddLevel(at - Vec3(110, 90, 110), at + Vec3(110, 60, 110), 0.5f); }
    }
    bool any = false;
    for (auto* d : g_dolls) if (d->state != 2) any = true;
    if (!any) { g_nRounds = 0; if (++turn % 8 == 0) MoveThings(dt, 1); return; }
    if (dt > 0.05f) dt = 0.05f;
    MoveThings(dt);
    Rounds();
    int awake = 0;
    for (auto* d : g_dolls) {
        if (d->state == 2) continue;
        if (d->state == 0) {
            bool shot = false; for (auto& s : g_shots) if (Mine(s, d) && !s.used && s.t > d->born + 0.05) shot = true;
            if (d->lying && !shot) continue;
            ReadPose(d);
            if (now - d->born < 0.03 && !d->lying) continue;         // two pictures of the pose, for its speed
            if (g_watch) { if (g_log) { fprintf(g_log, "%.3f %s 0", now, d->name); for (int i = 0; i < PARTS; i++) { Vec3 v = Bp(d, d->anim, kLead[i]); fprintf(g_log, " %.1f %.1f %.1f", v.GetX(), v.GetY(), v.GetZ()); } const int show[2] = {B_PELVIS, B_HEAD}; fprintf(g_log, " |"); for (int b : show) { Vec3 v = Bp(d, d->anim, b); fprintf(g_log, " %.1f %.1f %.1f", v.GetX(), v.GetY(), v.GetZ()); } fprintf(g_log, "\n"); fflush(g_log); } continue; }
            if (!Start(d)) { d->state = 2; continue; }
        } else if (!d->slack || g_log) ReadPose(d);
        TakeShots(d);
        if (!d->chosen && g_all && g_force >= 0) React(d, (int)(Rnd() * PARTS) % PARTS, d->org[CHEST] + d->front * 4);
        if (d->react > 0 && !d->slack) for (auto& i : d->id) BI().ActivateBody(i);        // still alive in there
        bool act = false; for (auto& i : d->id) if (BI().IsActive(i)) act = true;
        d->asleep = !act; if (!act) continue;
        awake++;
        if (++d->tick % 4 == 0) { Vec3 at = d->p[HIPS]; AddLevel(at - Vec3(80, 110, 80), at + Vec3(80, 60, 80)); }        // (it may roll on, or down the stairs)
        if (d->tick % 16 == 0 && d->org[HIPS].GetY() - d->p[HIPS].GetY() > 60) {     // off the edge of the world? nothing will ever stop them there
            float r[20] = {}; r[4] = 1e8f; Vec3 o = d->p[HIPS]; float a[3] = {o.GetX(), o.GetY() + 20, o.GetZ()}, b[3] = {o.GetX(), o.GetY() - 3000, o.GetZ()};
            ((void(__cdecl*)(float*, float*, float*, void*, int, int))0x46f8b0)(r, a, b, nullptr, 0x210000 | kSolid, 1);
            if (r[4] >= 1e8f) { Log("ragdoll: %s fell out of the level - left to the game", d->name); Drop(d); d->state = 2; continue; }
        }
        Muscles(d, dt);
        if (now - d->start > 6 + (d->react > 0 ? d->react + d->writhe : 0)) for (auto& i : d->id) {               // an unlucky pose must not tremble for ever
            float k = 1 - dt * 2; BI().SetLinearAndAngularVelocity(i, BI().GetLinearVelocity(i) * k, BI().GetAngularVelocity(i) * k);
        }
    }
    if (awake) {
        int n = (int)ceilf(dt * 120); if (n < 1) n = 1; if (n > 6) n = 6;
        g_sys->Update(dt, n, g_temp, g_jobs);
    }
    for (auto* d : g_dolls) if (d->state == 1) {
        if (!d->asleep && !ReadBody(d)) { Log("ragdoll: %s went wrong - left to the game", d->name); Drop(d); d->state = 2; continue; }
        if (!d->asleep) { At<int>(d->skel, 0x88) = 1; }
        if (g_log) {
            fprintf(g_log, "%.3f %s %d", now, d->name, d->asleep);
            for (int i = 0; i < PARTS; i++) fprintf(g_log, " %.1f %.1f %.1f", d->p[i].GetX(), d->p[i].GetY(), d->p[i].GetZ());
            fprintf(g_log, " |"); const int show[3] = {B_PELVIS, B_HEAD, B_LFOOT}; for (int b : show) { Vec3 v = Bp(d, d->anim, b); fprintf(g_log, " %.1f %.1f %.1f", v.GetX(), v.GetY(), v.GetZ()); }
            fprintf(g_log, "\n"); fflush(g_log);
        }
    }
    float ms = float(Ms() - t0); if (ms > g_costMax) g_costMax = ms;
}

// ---- inside the game ---------------------------------------------------------------------------------------
static void __fastcall Pose(uint8_t* skel) {    // the game has worked out where the bones are: ours take their place
    g_fk(skel);
    if (g_inFk) return;
    for (auto* d : g_dolls) if (d->skel == skel && d->state == 1 && d->posed) { Write(d); return; }
}
typedef int(__fastcall* SkinFn)(uint8_t* skin, void*, int force);
static SkinFn g_skin;
static int __fastcall Skin(uint8_t* skin, void* edx, int force) {
    uint8_t* skel = At<uint8_t*>(skin, 0x78);
    for (auto* d : g_dolls) if (d->skel == skel && d->state == 1) { if (!d->asleep || At<int>(skel, 0x88)) { At<int>(skel, 0x88) = 1; At<int>(skin, 0xb4) = 0; } break; }
    return g_skin(skin, edx, force);
}
typedef int(__fastcall* HitFn)(float* bullet, void*, uint8_t* ch, int flag, float x, float y, float z);
static HitFn g_hit;
static int __fastcall Hit(float* b, void* edx, uint8_t* ch, int flag, float x, float y, float z) {
    if (Readable(b, 24) && Readable(ch, 0x28)) {
        Vec3 dir(b[3] - b[0], b[4] - b[1], b[5] - b[2]); float l = dir.Length();
        if (l > 0.01f && l < 1e6f) { Shot& s = g_shots[g_shot]; s.ch = ch; s.t = Now(); s.feet = J(At<P3>(ch, 0x1c)); s.at = s.feet + Vec3(x, y, z); s.dir = dir / l; s.used = false; s.alive = Readable(ch, 0xdf4) && ch[0xdf0] != 4;
            g_shot = (g_shot + 1) % 32; }
    }
    return g_hit(b, edx, ch, flag, x, y, z);
}

typedef void(__fastcall* FlyFn)(float* bullet);
static FlyFn g_fly;
static void __fastcall Fly(float* b) {
    if (Readable(b, 24) && g_nRounds < 64) { Round& r = g_rounds[g_nRounds]; r.t = Now(); r.a = Vec3(b[0], b[1], b[2]); r.b = Vec3(b[3], b[4], b[5]);
        float l = (r.b - r.a).Length(); if (l > 0.01f && l < 1e6f) g_nRounds++; }
    g_fly(b);
}

void Init() {
    g_on = IniInt("Ragdoll", "Deaths", 0);
    if (!g_on) { Log("ragdolls: off"); return; }                        // (the game is left exactly as it was)
    g_react = IniInt("Ragdoll", "Stagger", 100) / 100.0f; g_time = IniInt("Ragdoll", "Muscles", 140) / 100.0f; g_push = IniInt("Ragdoll", "BulletPush", 100) / 100.0f;
    static const uintptr_t calls[2] = {0x5744e6, 0x5773fe};
    if (!Readable((void*)0x5744c0, 8) || memcmp((void*)0x5744c0, "\x83\xec\x34\x56\x8b\x74\x24\x3c", 8) || memcmp((void*)0x61cbb0, "\x6a\xff\x68", 3) || memcmp((void*)0x434780, "\x8b\x01\x56\x57", 4)
        || *(uint8_t*)calls[0] != 0xe8 || *(uint8_t*)calls[1] != 0xe8) {
        Log("ragdolls: this swat.exe build is not recognised, or another ragdoll mod is in - off"); g_on = 0; return;
    }
    g_fk = (FkFn)(calls[0] + 5 + *(int*)(calls[0] + 1));
    if (calls[1] + 5 + *(int*)(calls[1] + 1) != (uintptr_t)g_fk) { Log("ragdolls: off"); g_on = 0; return; }
    g_skin = (SkinFn)menu::Detour(0x5744c0, "\x83\xec\x34\x56\x8b\x74\x24\x3c", 8, (void*)Skin);
    char head[7]; memcpy(head, (void*)0x61cbb0, 7);
    g_hit = (HitFn)menu::Detour(0x61cbb0, head, 7, (void*)Hit);
    if (Readable((void*)0x61c190, 7) && !memcmp((void*)0x61c190, "\x6a\xff\x68", 3)) { memcpy(head, (void*)0x61c190, 7); g_fly = (FlyFn)menu::Detour(0x61c190, head, 7, (void*)Fly); }
    if (!g_skin || !g_hit) { Log("ragdolls: could not be put in"); g_on = 0; return; }
    for (uintptr_t c : calls) { int rel = (int)((uintptr_t)Pose - (c + 5)); WriteCode(c + 1, &rel, 4); }
    Log("ragdolls: on (stagger %.2f, muscles %.2f s, push %.2f)", g_react, g_time, g_push);
}

// ---- test rig ----------------------------------------------------------------------------------------------
static void Check(int n) {                      // the blocks against the game's own line test
    float eye[3]; if (!tags::Me(eye)) { Log("ragdoll: no player"); return; }
    StartPhysics(); Vec3 c(eye[0], eye[1], eye[2]); double t0 = Ms();
    int made = -(int)g_blocks.size(); AddLevel(c - Vec3::sReplicate(250), c + Vec3::sReplicate(250)); made += (int)g_blocks.size(); double t1 = Ms();
    g_sys->OptimizeBroadPhase();
    static uint32_t seed = 7; auto rnd = [&]() { seed = seed * 1664525 + 1013904223; return (seed >> 8) / 8388608.0f - 1; };
    int same = 0, both = 0, bad = 0; float worst = 0;
    for (int i = 0; i < n; i++) {
        Vec3 d = Unit(Vec3(rnd(), rnd(), rnd()), Vec3::sAxisX()) * 240, to = c + d;
        float r[20] = {}; r[4] = 1e8f; float a[3] = {c.GetX(), c.GetY(), c.GetZ()}, b[3] = {to.GetX(), to.GetY(), to.GetZ()};
        ((void(__cdecl*)(float*, float*, float*, void*, int, int))0x46f8b0)(r, a, b, nullptr, 0x10000 | kSolid, 1);
        RRayCast ray(RVec3(c * kM), d * kM); RayCastResult h;
        bool mine = g_sys->GetNarrowPhaseQuery().CastRay(ray, h, {}, SpecifiedObjectLayerFilter(L::LEVEL)), theirs = r[4] < 1e8f;
        if (mine) both++;
        float mf = mine ? h.mFraction * 240 : 240, tf = theirs ? sqrtf(r[4]) : 240; if (tf > 240) tf = 240;
        float e = fabsf(mf - tf); if (e < 0.5f) same++; else { bad++; if (e > worst) worst = e; if (bad <= 4) Log("ragdoll: line %d mine %.1f game %.1f", i, mf, tf); }
    }
    Log("ragdoll: check %d lines, %d the same, %d hit, worst %.1f; %d blocks in %.1f ms", n, same, both, worst, made, t1 - t0);
}
static void Doors(float deg) {                 // turns every door by hand, then compares lines through them with the game's
    for (auto& t : g_things) if (deg != 0) {
        float c = cosf(deg * kDeg), s = sinf(deg * kDeg); Mat m = {{{c, 0, -s}, {0, 1, 0}, {s, 0, c}, {0, 0, 0}}};
        m.r[3] = G(t.pivot - Through(m, t.pivot)); ((void(__thiscall*)(void*, void*))0x56ed80)(t.brush, &m);
    }
    for (int i = 0; i < 3; i++) { MoveThings(0.02f); g_sys->Update(0.02f, 1, g_temp, g_jobs); }
    static uint32_t seed = 9; auto rnd = [&]() { seed = seed * 1664525 + 1013904223; return (seed >> 8) / 8388608.0f - 1; };
    int n = 0, same = 0, hit = 0;
    for (auto& t : g_things) if (t.in) for (int i = 0; i < 40; i++) {
        AABox b = BI().GetTransformedShape(t.id).GetWorldSpaceBounds(); Vec3 c = b.GetCenter() / kM, e = b.GetExtent() / kM + Vec3::sReplicate(6);
        Vec3 from = c + Unit(Vec3(rnd(), rnd() * 0.3f, rnd()), Vec3::sAxisX()) * 90, d = (c + Vec3(rnd(), rnd(), rnd()) * e - from) * 1.6f, to = from + d;
        float r[20] = {}; r[4] = 1e8f; float a[3] = {from.GetX(), from.GetY(), from.GetZ()}, q[3] = {to.GetX(), to.GetY(), to.GetZ()};
        ((void(__cdecl*)(float*, float*, float*, void*, int, int))0x46f8b0)(r, a, q, nullptr, 0x200000 | kSolid, 1);
        RRayCast ray(RVec3(from * kM), d * kM); RayCastResult h;
        bool mine = g_sys->GetNarrowPhaseQuery().CastRay(ray, h, {}, SpecifiedObjectLayerFilter(L::THING)), theirs = r[4] < 1e8f;
        float l = d.Length(), mf = mine ? h.mFraction * l : l, tf = theirs ? sqrtf(r[4]) : l; if (tf > l) tf = l;
        n++; if (mine) hit++; if (fabsf(mf - tf) < 0.7f) same++; else if (n - same < 5) Log("  door %s: mine %.1f game %.1f of %.1f", i ? "" : "", mf, tf, l);
    }
    Log("ragdoll: %d lines at %d things, %d hit, %d the same as the game's", n, (int)g_things.size(), hit, same);
}
void Tune(const char* s) {
    if (!strncmp(s, "check ", 6)) Check(atoi(s + 6));
    else if (!strncmp(s, "doors ", 6)) Doors((float)atof(s + 6));
    else if (!strncmp(s, "watch ", 6)) g_watch = atoi(s + 6);
    else if (!strncmp(s, "away ", 5)) g_away = atoi(s + 5);
    else if (!strncmp(s, "log ", 4)) { if (g_log) fclose(g_log); g_log = nullptr; char p[MAX_PATH]; _snprintf(p, MAX_PATH, "%srig_doll.txt", g_dir); if (atoi(s + 4)) g_log = fopen(p, "w"); }
    else if (!strncmp(s, "set ", 4)) sscanf(s, "set %f %f %f %f %f", &g_time, &g_guide, &g_push, &g_tone, &g_topple);
    else if (!strncmp(s, "react ", 6)) g_force = (float)atof(s + 6);
    else if (!strncmp(s, "all ", 4)) g_all = atoi(s + 4);
    else if (!strncmp(s, "where", 5)) {         // has anybody gone through the floor or a wall?
        int ok = 0, bad = 0, up = 0;
        for (auto* d : g_dolls) if (d->state == 1) {
            auto line = [&](Vec3Arg f, Vec3Arg t, float* at) { float r[20] = {}; r[4] = 1e8f; float a[3] = {f.GetX(), f.GetY(), f.GetZ()}, b[3] = {t.GetX(), t.GetY(), t.GetZ()};
                ((void(__cdecl*)(float*, float*, float*, void*, int, int))0x46f8b0)(r, a, b, nullptr, 0x210000 | kSolid, 1); *at = sqrtf(r[4]); return r[4] < 1e8f; };
            float dn, side; bool floor_ = line(d->p[HIPS], d->p[HIPS] - Vec3(0, 60, 0), &dn), wall = line(d->org[CHEST], d->p[CHEST] + Vec3(0, 3, 0), &side);
            Vec3 lo = d->p[0]; for (auto& q : d->p) lo = Vec3::sMin(lo, q);
            if (d->org[0].GetY() - d->p[0].GetY() > 60) {      // fell a long way: was there anything under them, by the game's own test, doors and lids included?
                float r[20] = {}; r[4] = 1e8f; Vec3 o = d->org[0]; float a[3] = {o.GetX(), o.GetY(), o.GetZ()}, b[3] = {o.GetX(), o.GetY() - 400, o.GetZ()};
                ((void(__cdecl*)(float*, float*, float*, void*, int, int))0x46f8b0)(r, a, b, nullptr, 0x210000 | kSolid, 1);
                Log("  %s fell %.0f from %.0f %.0f %.0f; the game finds ground %.0f below where they died", d->name, o.GetY() - d->p[0].GetY(), o.GetX(), o.GetY(), o.GetZ(), r[4] < 1e8f ? sqrtf(r[4]) : -1);
            }
            if (floor_ && dn < 16 && !wall) ok++; else { (floor_ && dn < 30 ? up : bad)++; Log("  %s floor %s %.0f below the hips, %s, moved %.0f down %.0f, asleep %d", d->name, floor_ ? "" : "none", dn, wall ? "something between" : "clear", (d->p[0] - d->org[0]).Length(), d->org[0].GetY() - d->p[0].GetY(), d->asleep); }
        }
        Log("ragdoll: %d lie well, %d high or behind something, %d wrong; dearest frame %.1f ms", ok, up, bad, g_costMax); g_costMax = 0;
    }
    else if (!strncmp(s, "say", 3)) {
        Log("ragdoll: %d bodies, %d blocks, %d things, dearest frame %.1f ms", (int)g_dolls.size(), (int)g_blocks.size(), (int)g_things.size(), g_costMax); g_costMax = 0;
        for (auto* d : g_dolls) Log("  %s state %d asleep %d hips %.0f %.0f %.0f feet %.0f", d->name, d->state, d->asleep, d->p[0].GetX(), d->p[0].GetY(), d->p[0].GetZ(), At<float>(d->ch, 0x20));
    }
}
}  // namespace doll
#endif
