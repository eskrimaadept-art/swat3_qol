// Viewmodel: the player's own arms and weapon drawn in front of the camera, as in a modern
// first-person shooter. Nothing is replaced: the officer the game animates anyway (reload, take
// out, put away) is read from memory, already posed, and the arms + weapon are moved as one rigid
// piece from the world to a fixed place before the camera. Whatever models are installed are used.
#include "qol.h"
#include "hooks.h"
#include "frontend.h"
#include "gamefix.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace vm {

Config g_vm;
float g_tune[8] = {4.4f, -6.4f, 5.0f, 3.0f, -1.5f, 0.0f, 54.0f, 0};   // right, up, forward; yaw, pitch, roll; field of view

static float g_elbow[6] = {7, -17, 5, 10, -17, 0};                   // where the forearms come from: left (outwards, up, forward), right

// ---- small maths: a point goes p.x*r[0] + p.y*r[1] + p.z*r[2] + r[3], as in the game -----------
struct V3 { float x, y, z; };
static V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
static V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
static V3 operator*(V3 a, float k) { return {a.x * k, a.y * k, a.z * k}; }
static float Dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static V3 Cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
static V3 Norm(V3 a) { float l = sqrtf(Dot(a, a)); return l > 1e-6f ? a * (1 / l) : a; }
struct Mat { V3 r[4]; };
static V3 Dir(const Mat& m, V3 p) { return m.r[0] * p.x + m.r[1] * p.y + m.r[2] * p.z; }
static V3 Pt(const Mat& m, V3 p) { return Dir(m, p) + m.r[3]; }
static Mat Mul(const Mat& a, const Mat& b) { return {{Dir(b, a.r[0]), Dir(b, a.r[1]), Dir(b, a.r[2]), Pt(b, a.r[3])}}; }   // first a, then b
static Mat Inv(const Mat& m) {                                  // rotation (or mirrored) + shift
    Mat o;
    o.r[0] = {m.r[0].x, m.r[1].x, m.r[2].x}; o.r[1] = {m.r[0].y, m.r[1].y, m.r[2].y}; o.r[2] = {m.r[0].z, m.r[1].z, m.r[2].z};
    o.r[3] = {0, 0, 0}; o.r[3] = Dir(o, m.r[3]) * -1;
    return o;
}
static Mat Mix(const Mat& a, const Mat& b, float k) {
    Mat o;
    for (int i = 0; i < 4; i++) o.r[i] = a.r[i] + (b.r[i] - a.r[i]) * k;
    o.r[0] = Norm(o.r[0]);
    o.r[1] = Norm(o.r[1] - o.r[0] * Dot(o.r[0], o.r[1]));
    o.r[2] = Norm(o.r[2] - o.r[0] * Dot(o.r[0], o.r[2]) - o.r[1] * Dot(o.r[1], o.r[2]));
    return o;
}
// Turn in camera space (x right, y up, z forward): yaw to the right, pitch up, roll clockwise; degrees
static Mat Turn(float yaw, float pitch, float roll) {
    const float d = 0.0174532925f;
    float cy = cosf(yaw * d), sy = sinf(yaw * d), cp = cosf(pitch * d), sp = sinf(pitch * d), cr = cosf(roll * d), sr = sinf(roll * d);
    Mat R = {{{cr, -sr, 0}, {sr, cr, 0}, {0, 0, 1}, {0, 0, 0}}}, P = {{{1, 0, 0}, {0, cp, -sp}, {0, sp, cp}, {0, 0, 0}}}, Y = {{{cy, 0, -sy}, {0, 1, 0}, {sy, 0, cy}, {0, 0, 0}}};
    return Mul(Mul(R, P), Y);
}

// ---- the game's models -------------------------------------------------------------------------
template <class T> static T& At(const void* p, int o) { return *(T*)((uint8_t*)p + o); }

struct Skin { uint8_t *skin, *mesh, *skel, *bones; int nbones; };

static bool GetSkin(uint8_t* wrap, Skin* s) {                   // body-model wrapper -> its current skin
    int cur = At<int>(wrap, 0x28);
    if (cur < 0 || cur > 3) return false;
    uint32_t h = At<uint32_t>(wrap, 0x10 + 4 * cur);
    uint8_t* e = QolEngine();
    if (!h || !e) return false;
    uint8_t** table = At<uint8_t**>(e, 0x180);
    if (!Readable(table + (h & 0xffff), 4)) return false;
    s->skin = table[h & 0xffff];
    if (!Readable(s->skin, 0xb8)) return false;
    s->mesh = At<uint8_t*>(s->skin, 0x80); s->skel = At<uint8_t*>(s->skin, 0x78);
    if (!Readable(s->mesh, 0x78) || !Readable(s->skel, 0x94)) return false;
    s->bones = At<uint8_t*>(s->skel, 0x50); s->nbones = At<int>(s->skel, 0x54);
    return s->nbones > 0 && s->nbones < 200 && Readable(s->bones, s->nbones * 0x94) && Readable(At<void*>(s->skin, 0x7c), 12);
}
static Mat Bone(const Skin& s, int i) { return At<Mat>(s.bones, i * 0x94 + 0x18); }
static int Parent(const Skin& s, int i) { return At<uint16_t>(s.bones, i * 0x94 + 0x14); }

// ---- light: the lamps of the room the officer stands in, as the game applies them ----------------
struct Light { V3 ambient, key, dir; };                         // dir: towards the lamp, camera space
static Light RoomLight(const Skin& body, V3 at, const Mat& toCam) {
    Light l = {{0.45f, 0.45f, 0.45f}, {0.4f, 0.4f, 0.4f}, Norm({0.3f, 0.8f, -0.5f})};
    uint8_t** zone = At<uint8_t**>(body.skin, 0x4c);
    if (!At<int>(body.skin, 0x50) || !Readable(zone, 4) || !Readable(*zone, 0x48)) return l;
    uint8_t** lamps = At<uint8_t**>(*zone, 0x3c); int n = At<int>(*zone, 0x40);
    if (n <= 0 || n > 4096 || !Readable(lamps, n * 4)) return l;
    V3 sum = {0, 0, 0}, key = {0, 0, 0}, keyPos = {0, 0, 0}; float best = -1; bool sun = false; int used = 0;
    for (int i = 0; i < n; i++) {
        uint8_t* L = lamps[i];
        if (!Readable(L, 0x68) || !(L[0xc] & 1) || (L[0xd] & 0x80)) continue;   // (0x8000: a flashlight)
        V3 c = At<V3>(L, 0x28), p = At<V3>(L, 0x10);
        if (At<int>(L, 8) == 2) { sum = sum + c; used++; continue; }   // light without a source
        V3 lo = At<V3>(L, 0x38), hi = At<V3>(L, 0x44);
        if (at.x < lo.x || at.x > hi.x || at.y < lo.y || at.y > hi.y || at.z < lo.z || at.z > hi.z) continue;
        bool isSun = (L[0xc] & 2) != 0;
        if (!isSun) {
            V3 d = at - p; float k = 1 - Dot(d, d) * At<float>(L, 0x64);   // (0x64: one over the reach squared, as the game does at 0x575927)
            if (k <= 0) continue;
            c = c * (k > 1 ? 1 : k);
        }
        float lum = 0.3f * c.x + 0.59f * c.y + 0.11f * c.z;
        used++;
        if (!sun && (isSun || lum > best)) { sum = sum + key; key = c; keyPos = p; best = lum; sun = isSun; }
        else sum = sum + c;
    }
    if (!used) return l;
    l.ambient = {sum.x > 0.6f ? 0.6f : sum.x, sum.y > 0.6f ? 0.6f : sum.y, sum.z > 0.6f ? 0.6f : sum.z};
    l.key = key;
    if (best >= 0) l.dir = Norm(Dir(toCam, keyPos - at));
    // never pitch black: the hands should stay visible
    float* a = &l.ambient.x;
    for (int i = 0; i < 3; i++) if (!(a[i] > 0.1f)) a[i] = 0.1f;
    return l;
}

// How bright it is where someone stands (0..1), for blood (gore.cpp)
float LightAt(uint8_t* wraps, const float* at) {
    Skin s;
    if (!Readable(wraps, 0x38) || !GetSkin(wraps, &s)) return 1;
    Light l = RoomLight(s, {at[0], at[1], at[2]}, {{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0, 0, 0}}});
    float v = 0.3f * (l.ambient.x + l.key.x * 0.7f) + 0.59f * (l.ambient.y + l.key.y * 0.7f) + 0.11f * (l.ambient.z + l.key.z * 0.7f);
    return v > 1 ? 1 : v;
}

// ---- drawing -----------------------------------------------------------------------------------
struct TL { float x, y, z, rhw; uint32_t color, spec; float u, v; };
struct Vert { V3 p; float u, v; uint32_t c; };
static const float kNear = 1.2f, kFar = 200;
static float g_cx, g_cy, g_f;
static Vec<TL> g_out;
static int g_tris[2], g_notex;                                  // for the test rig

static void Put(const Vert& a) {
    float w = 1 / a.p.z;
    TL t = {g_cx + a.p.x * g_f * w, g_cy - a.p.y * g_f * w, (a.p.z - kNear) * kFar / (kFar - kNear) * w, w, a.c, 0, a.u, a.v};
    g_out.push(t);
}
static Vert Lerp(const Vert& a, const Vert& b, float k) {
    Vert o; o.p = a.p + (b.p - a.p) * k; o.u = a.u + (b.u - a.u) * k; o.v = a.v + (b.v - a.v) * k; o.c = 0xff000000;
    for (int s = 0; s < 24; s += 8) { float x = (a.c >> s) & 255, y = (b.c >> s) & 255; o.c |= (uint32_t)(x + (y - x) * k) << s; }
    return o;
}
static void Tri(const Vert& a, const Vert& b, const Vert& c) {  // cut off where it passes the camera
    const Vert* in[3] = {&a, &b, &c}; Vert out[4]; int n = 0;
    for (int i = 0; i < 3; i++) {
        const Vert &p = *in[i], &q = *in[(i + 1) % 3];
        bool pi = p.p.z >= kNear, qi = q.p.z >= kNear;
        if (pi) out[n++] = p;
        if (pi != qi) out[n++] = Lerp(p, q, (kNear - p.p.z) / (q.p.z - p.p.z));
    }
    for (int i = 2; i < n; i++) { Put(out[0]); Put(out[i - 1]); Put(out[i]); }
}
static void Flush() {
    if (g_out.size()) be::DrawPrimitiveTL(D3DPT_TRIANGLELIST, 0x1c4, g_out.p, g_out.size());
    g_out.clear();
}

// A forearm turned at the wrist, so that the elbow points at our own shoulder: the officer the game
// animates holds the weapon lower than the camera would like, with the elbows in view.
struct Bend { int fore, hand; V3 shoulder; Mat turn; V3 wrist, dir; };
static Mat Swing(V3 from, V3 to, V3 pivot) {                    // the shortest turn from one direction to another
    V3 k = Cross(from, to); float c = Dot(from, to);
    Mat m = {{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0, 0, 0}}};
    if (c > -0.98f) {
        V3 e[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
        for (int i = 0; i < 3; i++) m.r[i] = e[i] * c + Cross(k, e[i]) + k * (Dot(k, e[i]) / (1 + c));
    }
    m.r[3] = pivot - Dir(m, pivot);
    return m;
}

static bool g_partShown[100];                                   // surfaces to draw even while the game hides them
// want: which bones to draw (nullptr = all). joints: where those bones are instead of where the game has them.
// part: a surface that has moved by itself (the magazine), by the start of its name
static void DrawSkin(const Skin& s, const Mat& T, const Light& l, const bool* want, const Bend* bend, const Mat* joints = nullptr, const char* part = nullptr, const Mat* partAt = nullptr) {
    uint8_t* m = s.mesh;
    const uint16_t* vt = At<uint16_t*>(m, 0x34); int nv = At<int>(m, 0x30);          // uv, position, normal, colour
    int npos = At<int>(m, 0x38), nblend = At<int>(m, 0x40);
    const V3* pos = At<V3*>(s.skin, 0x7c);
    const float* uv = At<float*>(m, 0x50); int nuv = At<int>(m, 0x4c);
    const uint16_t* tr = At<uint16_t*>(m, 0x58); int nt = At<int>(m, 0x54);
    const uint16_t* gr = At<uint16_t*>(m, 0x60); int ng = At<int>(m, 0x5c);
    uint8_t** mats = At<uint8_t**>(s.skin, 0x94);
    int np = npos + nblend;
    if (nv <= 0 || nv > 20000 || np <= 0 || np > 20000 || nt <= 0 || nt > 40000 || ng <= 0 || ng > 500 || nuv <= 0) return;
    if (!Readable(vt, nv * 8) || !Readable(pos, np * 12) || !Readable(uv, nuv * 8) || !Readable(tr, nt * 8) || !Readable(gr, ng * 8) || !Readable(mats, 4)) return;

    static Vec<uint8_t> use; use.resize(np);
    static Vec<float> fw[2]; for (auto& f : fw) { f.resize(np); memset((void*)f.p, 0, np * sizeof(float)); }   // share of the forearms
    memset(use.p, want ? 0 : 1, np);
    if (want) {
        const uint16_t* as = At<uint16_t*>(m, 0x6c); int na = At<int>(m, 0x68);      // bone, first position, count
        if (na <= 0 || na > 2000 || !Readable(as, na * 8)) return;
        for (int i = 0; i < na; i++) if (as[4 * i] < s.nbones && want[as[4 * i]])
            for (int k = as[4 * i + 1], e = k + as[4 * i + 2]; k < e && k < np; k++) { use.p[k] = 1; for (int a = 0; a < 2; a++) if (bend && as[4 * i] == bend[a].fore) fw[a].p[k] = 1; }
        const uint16_t* b = At<uint16_t*>(m, 0x48);                                  // count, then (position, weight) each
        for (int i = 0; i < nblend && Readable(b, 2); i++) {
            int n = *b++; float in = 0, all = 0;
            if (!Readable(b, n * 6)) return;
            for (int k = 0; k < n; k++, b += 3) { float w; memcpy(&w, b + 1, 4); all += w; if (b[0] < np && use.p[b[0]]) { in += w; for (auto& f : fw) f.p[npos + i] += w * f.p[b[0]]; } }
            use.p[npos + i] = in > all * 0.5f;
            if (all > 0) for (auto& f : fw) f.p[npos + i] /= all;
        }
    }
    static Vec<V3> posed;
    if (joints && want) {
        const V3* rest = At<V3*>(m, 0x3c); const uint16_t* as = At<uint16_t*>(m, 0x6c); int na = At<int>(m, 0x68);
        if (!Readable(rest, npos * 12)) return;
        posed.resize(np); memset((void*)posed.p, 0, np * sizeof(V3));
        for (int i = 0; i < na; i++) if (as[4 * i] < s.nbones && want[as[4 * i]])
            for (int k = as[4 * i + 1], e = k + as[4 * i + 2]; k < e && k < npos; k++) posed.p[k] = Pt(joints[as[4 * i]], rest[k]);
        const uint16_t* b = At<uint16_t*>(m, 0x48);
        for (int i = 0; i < nblend; i++) {                      // seams: only as far as they belong to the arms
            int n = *b++; float in = 0; V3 sum = {0, 0, 0};
            for (int k = 0; k < n; k++, b += 3) { float w; memcpy(&w, b + 1, 4); if (b[0] < np && use.p[b[0]]) { in += w; sum = sum + posed.p[b[0]] * w; } }
            if (in > 0) posed.p[npos + i] = sum * (1 / in);
        }
        pos = posed.p;
    }
    static Vec<V3> cp, nrm; cp.resize(np); nrm.resize(np);
    for (int i = 0; i < np; i++) {
        V3 q = Pt(T, pos[i]);
        for (int a = 0; a < 2 && bend; a++) if (fw[a].p[i] > 0) {
            V3 r = Pt(bend[a].turn, q);
            float along = Dot(r - bend[a].wrist, bend[a].dir);
            if (along > 2) r = r + bend[a].dir * ((along - 2) * 1.3f);    // longer, so that its end stays out of view
            q = q + (r - q) * fw[a].p[i];
        }
        cp.p[i] = q; nrm.p[i] = {0, 0, 0};
    }
    auto P = [&](int v) { return v < nv ? (int)vt[4 * v + 1] : 0; };
    // The two sides of a triangle keep their order through T only if T does not mirror
    float side = Dot(Cross(T.r[0], T.r[1]), T.r[2]) < 0 ? -1.f : 1.f;
    if (posed.size() && pos == posed.p) side = -side;            // (these bones are already in camera space, which mirrors)
    for (int i = 0; i < nt; i++) {
        int a = P(tr[4 * i]), b = P(tr[4 * i + 1]), c = P(tr[4 * i + 2]);
        if (a >= np || b >= np || c >= np || !(use.p[a] && use.p[b] && use.p[c])) continue;
        V3 n = Norm(Cross(cp.p[b] - cp.p[a], cp.p[c] - cp.p[a])) * side;
        nrm.p[a] = nrm.p[a] + n; nrm.p[b] = nrm.p[b] + n; nrm.p[c] = nrm.p[c] + n;
    }
    for (int g = 0; g < ng; g++) {
        int mi = gr[4 * g], first = gr[4 * g + 1], cnt = gr[4 * g + 2];
        if (!Readable(mats + mi, 4) || !Readable(mats[mi], 0x38) || first + cnt > nt) continue;
        bool moved = part && !_strnicmp((char*)mats[mi], part, strlen(part));
        if (!(mats[mi][0x34] & 1) && !(moved && mi < 100 && g_partShown[mi])) continue;
        uint8_t* img = At<uint8_t*>(mats[mi], 0x20);
        uint8_t* lvl = Readable(img, 0x44) && At<int>(img, 0x40) > 0 ? At<uint8_t*>(img, 0x30) : nullptr;
        if (!Readable(lvl, 0x1c)) continue;
        for (int i = first; i < first + cnt; i++) {
            const uint16_t* t = tr + 4 * i; Vert v[3]; bool ok = true;
            for (int k = 0; k < 3 && ok; k++) {
                int q = P(t[k]), w = t[k] < nv ? vt[4 * t[k]] : 0;
                if (q >= np || w >= nuv || !use.p[q]) { ok = false; break; }
                V3 nn = Norm(nrm.p[q]);
                if (moved) nn = Dir(*partAt, nn);
                float d = Dot(nn, l.dir); if (d < 0) d = 0;
                float c[3] = {l.ambient.x + l.key.x * d, l.ambient.y + l.key.y * d, l.ambient.z + l.key.z * d};
                v[k].p = moved ? Pt(*partAt, cp.p[q]) : cp.p[q]; v[k].u = uv[2 * w]; v[k].v = uv[2 * w + 1]; v[k].c = 0xff000000;
                for (int j = 0; j < 3; j++) { float x = c[j] * 210; v[k].c |= (uint32_t)(x > 255 ? 255 : x < 0 ? 0 : x) << (16 - 8 * j); }
            }
            if (ok) Tri(v[0], v[1], v[2]);
        }
        g_tris[want ? 0 : 1] += g_out.size() / 3;
        if (g_out.size() && FrontUseTexture(At<void*>(lvl, 0x18))) Flush(); else if (g_out.size()) g_notex++;
        g_out.clear();
    }
}

// The weapon's "MUZZLE" surface: a hidden triangle at the end of the barrel, which only firearms have
static int MuzzleGroup(const Skin& s) {
    const uint16_t* gr = At<uint16_t*>(s.mesh, 0x60); int ng = At<int>(s.mesh, 0x5c); uint8_t** mats = At<uint8_t**>(s.skin, 0x94);
    if (ng <= 0 || ng > 500 || !Readable(gr, ng * 8)) return -1;
    for (int g = 0; g < ng; g++)
        if (Readable(mats + gr[4 * g], 4) && Readable(mats[gr[4 * g]], 0x38) && !_strnicmp((char*)mats[gr[4 * g]], "MUZZLE", 6)) return g;
    return -1;
}
static bool Silenced(const Skin& s) {                           // a visible "SUP..." surface
    int n = At<int>(s.skin, 0x98); uint8_t** mats = At<uint8_t**>(s.skin, 0x94);
    for (int i = 0; i < n && i < 100; i++)
        if (Readable(mats + i, 4) && Readable(mats[i], 0x38) && !_strnicmp((char*)mats[i], "SUP", 3) && (mats[i][0x34] & 1)) return true;
    return false;
}
static bool MuzzleAt(const Skin& s, int group, V3* world) {
    const uint16_t* tr = At<uint16_t*>(s.mesh, 0x58) + 4 * At<uint16_t*>(s.mesh, 0x60)[4 * group + 1];
    if (!Readable(tr, 6)) return false;
    int v = tr[0]; if (v >= At<int>(s.mesh, 0x30)) return false;
    int q = At<uint16_t*>(s.mesh, 0x34)[4 * v + 1]; if (q >= At<int>(s.mesh, 0x38)) return false;
    *world = At<V3*>(s.skin, 0x7c)[q];
    return true;
}
// How a weapon model lies: SWAT 3's own along -y with the sights towards +z, but some mods build theirs
// along -z. Found from where the muzzle is. Then: how long it is and where its barrel and rear end are.
struct Shape { uint8_t* mesh; int npos; V3 side, up, fwd, rear; float length; };
static const Shape* GunShape(const Skin& s, int group) {
    static Shape cache[16]; static int next;
    int npos = At<int>(s.mesh, 0x38);
    for (auto& c : cache) if (c.mesh == s.mesh && c.npos == npos) return &c;
    const V3* rest = At<V3*>(s.mesh, 0x3c);                     // in the weapon's own space
    V3 m;
    if (npos <= 0 || npos > 20000 || !Readable(rest, npos * 12) || !MuzzleAt(s, group, &m)) return nullptr;
    m = Pt(Inv(Bone(s, 0)), m);
    Shape c = {}; c.mesh = s.mesh; c.npos = npos;
    float ax = fabsf(m.x), ay = fabsf(m.y), az = fabsf(m.z);
    if (az > ay && az > ax) { c.fwd = {0, 0, m.z < 0 ? -1.f : 1.f}; c.up = {0, 1, 0}; }
    else if (ax > ay) { c.fwd = {m.x < 0 ? -1.f : 1.f, 0, 0}; c.up = {0, 0, 1}; }
    else { c.fwd = {0, m.y < 0 ? -1.f : 1.f, 0}; c.up = {0, 0, 1}; }
    c.side = Cross(c.fwd, c.up);                                // to our right
    float back = 1e9f;
    for (int i = 0; i < npos; i++) { float d = Dot(rest[i], c.fwd); if (d < back) back = d; }
    float front = Dot(m, c.fwd);
    c.length = front - back; c.rear = m - c.fwd * c.length;
    if (!(c.length > 2 && c.length < 100)) return nullptr;
    Log("viewmodel: weapon model %.0f long, lies along %s%s", c.length, c.fwd.x + c.fwd.y + c.fwd.z < 0 ? "-" : "+", c.fwd.x ? "x" : c.fwd.y ? "y" : "z");
    cache[next] = c;
    const Shape* r = &cache[next]; next = (next + 1) & 15;
    return r;
}
#include "handanim.h"
static int g_move = 100, g_lower = 1;                             // walking motion, per cent; weapon lowered while running
static float g_run[6] = {-35, -25, 11, 5, 4.2f, 5};                 // running: yaw, pitch, roll, offset
static int g_vmLog, g_fake; static float g_fakeStep;               // for testing: 1 = as if walking, 2 = running, at this point of a step
static int g_inertia = 100;                                      // how much the weapon trails the view, per cent
static void DrawFlash(const Skin& s, int group, const Mat& T, float size) {
    static be::Tex* tex;
    if (!tex) {
        static uint32_t px[64 * 64];
        for (int y = 0; y < 64; y++) for (int x = 0; x < 64; x++) {
            float dx = (x - 31.5f) / 31.5f, dy = (y - 31.5f) / 31.5f, r = sqrtf(dx * dx + dy * dy), a = atan2f(dy, dx);
            float star = 0.55f + 0.45f * cosf(5 * a) * cosf(3 * a + 1), v = (1 - r / (0.35f + 0.65f * star));
            if (v < 0) v = 0; v = powf(v, 1.3f) * 1.8f;
            auto c = [](float f) { return (uint32_t)(f > 1 ? 255 : f * 255); };
            px[y * 64 + x] = 0xff000000 | c(v) << 16 | c(v * v * 0.85f) << 8 | c(v * v * v * 0.55f);
        }
        tex = be::TexCreate(64, 64, false);
        if (!tex) return;
        be::TexUpload(tex, px, 64 * 4);
    }
    V3 c;
    if (!MuzzleAt(s, group, &c)) return;
    c = Pt(T, c);
    float a = (rand() % 628) * 0.01f, x = cosf(a) * size, y = sinf(a) * size;
    Vert k[4] = {{{c.x - x + y, c.y - y - x, c.z}, 0, 0, 0xffffffff}, {{c.x + x + y, c.y + y - x, c.z}, 1, 0, 0xffffffff},
                 {{c.x + x - y, c.y + y + x, c.z}, 1, 1, 0xffffffff}, {{c.x - x - y, c.y - y + x, c.z}, 0, 1, 0xffffffff}};
    be::SetRenderState6(D3DRENDERSTATE_ALPHABLENDENABLE, 1); be::SetRenderState6(D3DRENDERSTATE_ZWRITEENABLE, 0);
    be::SetRenderState6(D3DRENDERSTATE_SRCBLEND, D3DBLEND_ONE); be::SetRenderState6(D3DRENDERSTATE_DESTBLEND, D3DBLEND_ONE);
    be::SetTexture(0, tex, false);
    Tri(k[0], k[1], k[2]); Tri(k[0], k[2], k[3]); Flush();
}

// ---- per frame ---------------------------------------------------------------------------------
static bool g_drawn, g_say, g_forceFlash;
static int g_seen;                                              // shots, for the test rig
void NewFrame() { g_drawn = false; }

void Draw() {
    if (g_drawn) return;
    g_drawn = true;
    torch::WorldDone();
    flare::WorldDone();
    static uint8_t* lastMe; static uint8_t* lastItem; static Mat hold, cur; static bool have; static LONGLONG lastT; static V3 lastEye, lastF;
    static int lastShots; static float kick, kickV, tilt, stride, pace, moving, running, shortGun, sinceShot = 9, lagX, lagY, lagVX, lagVY, strafe, flash;
    if (!g_vm.on || g_rawVfov < 1.0f) { have = false; return; }
    uint8_t* R = QolRenderer();
    if (!Readable(R, 0x80) || !Readable(At<void*>(R, 0x7c), 0x5c)) return;
    V3 eye; uint8_t* me = tags::Me(&eye.x);
    if (!me || me[0xdf0] == 3 || me[0xdf0] == 4) { have = false; return; }
    uint8_t* wraps = At<uint8_t*>(me, 0x2dc); int nw = At<int>(me, 0x2e0);
    if (nw < 2 || nw > 16 || !Readable(wraps, nw * 0x38)) return;
    Skin body, gun;
    if (!GetSkin(wraps, &body)) return;
    bool haveGun = GetSkin(wraps + 0x38, &gun);
    // The game's skeletons, by number of bones: SWAT officers, adults, women, children. Fingers follow the hand.
    struct Rig { int bones, foreL, handL, lastL, foreR, handR, lastR; };
    static const Rig rigs[] = {{52, 8, 9, 24, 27, 28, 43}, {37, 11, 12, 18, 21, 22, 28}, {34, 8, 9, 15, 18, 19, 25}, {40, 14, 15, 21, 24, 25, 31}};
    const Rig* rig = nullptr;
    for (auto& r : rigs) if (r.bones == body.nbones && Parent(body, r.handL) == r.foreL && Parent(body, r.handR) == r.foreR) rig = &r;
    if (!rig) { LogOnce("vmbones", "viewmodel: unknown skeleton (%d bones)", body.nbones); return; }
    typedef void(__thiscall * Update)(void*, int);              // the game stops posing what it does not draw
    ((Update)0x5744c0)(body.skin, 1);
    if (haveGun) ((Update)0x5744c0)(gun.skin, 1);

    const float* M = &At<float>(At<uint8_t*>(R, 0x7c), 0x2c);   // world -> camera, scaled; made plain here
    V3 cr = Norm({M[0], M[3], M[6]}), cu = Norm({M[1], M[4], M[7]}), cf = Norm({M[2], M[5], M[8]});
    Mat toCam = {{{cr.x, cu.x, cf.x}, {cr.y, cu.y, cf.y}, {cr.z, cu.z, cf.z}, {0, 0, 0}}};
    toCam.r[3] = Dir(toCam, eye) * -1;

    LARGE_INTEGER now, freq; QueryPerformanceCounter(&now); QueryPerformanceFrequency(&freq);     // (GetTickCount moves in steps longer than a frame)
    float dt = (float)((double)(now.QuadPart - lastT) / (double)freq.QuadPart); lastT = now.QuadPart;
    if (dt > 0.25f) { dt = 0; have = false; }
    if (dt < 0) dt = 0;
    int state = me[0x9a8];                                      // 0 ready, 1 take out, 2 put away, 3 reload, 4 use, 5 cancel
    uint8_t** items = At<uint8_t**>(me, 0x8fc); uint8_t* item = nullptr;
    if (Readable(items + me[0x914], 4)) item = items[me[0x914]];
    int muzzle = haveGun ? MuzzleGroup(gun) : -1;
    if (state != 1 && state != 2 && muzzle < 0) { have = false; return; }   // hands empty, grenades, tools: not yet
    if (me != lastMe) have = false;

    // recoil
    int shots = Readable(item, 0xcc) ? item[0xc8] : 0;             // counts up with every shot
    if (item == lastItem && shots != lastShots && (uint8_t)(shots - lastShots) < 20 && muzzle >= 0) { kickV += 26; sinceShot = 0; flash = g_forceFlash ? 0.5f : 0.045f; g_seen++; }
    lastItem = item; lastShots = shots;
    for (float left = dt; left > 0; left -= 0.004f) {           // a stiff spring, in small steps
        float h = left < 0.004f ? left : 0.004f;
        kickV += (-420 * kick - 34 * kickV) * h; kick += kickV * h;
    }
    if (kick > 1.6f) kick = 1.6f;
    // walking, and the weapon trailing behind the view
    V3 step = eye - lastEye; step.y = 0; float dist = have ? sqrtf(Dot(step, step)) : 0;
    if (dist > 40) dist = 0;                                    // moved by the game
    static V3 vel;                                              // smoothed: the officer moves in steps longer than a picture
    if (!have) { vel = {0, 0, 0}; stride = moving = running = 0; }
    else if (dt > 0) vel = vel + ((dist > 0 ? step * (1 / dt) : V3{0, 0, 0}) - vel) * (1 - expf(-dt * 7));
    pace = sqrtf(Dot(vel, vel));
    // Steps: the weapon swings with the officer's own feet (posed above), so it keeps time with any animation
    {
        V3 dir = pace > 5 ? vel * (1 / pace) : V3{0, 0, 0};
        float apart = Dot(Bone(body, rig->lastR + 3).r[3] - Bone(body, rig->lastR + 7).r[3], dir) / 14;   // left foot ahead: +
        apart = apart > 1.3f ? 1.3f : apart < -1.3f ? -1.3f : apart;
        stride += (apart - stride) * (1 - expf(-dt * 18));
        float m = pace / 90; moving += ((m > 1 ? 1.f : m) - moving) * (1 - expf(-dt * 8));
        // Running forwards: carried low and across the body; back up at once to shoot
        sinceShot += dt;
        float ahead = pace > 5 ? Dir(toCam, vel).z / pace : 0;
        bool low = g_lower && state == 0 && sinceShot > 0.8f && ahead > 0.6f && pace > (running > 0.3f ? 100 : 135);
        running += ((low ? 1.f : 0.f) - running) * (1 - expf(-dt * (low ? 5 : sinceShot < 0.8f ? 22 : 9)));
        if (g_fake) { stride = g_fakeStep; moving = 1; running = g_fake == 2 ? 1.f : 0.f; }
        if (g_vmLog) Log("vmw pace %.0f stride %.2f moving %.2f run %.2f dt %.4f", pace, stride, moving, running, dt);
    }
    // Inertia: turning leaves the weapon pointing where it was; a slightly loose spring brings it along,
    // so it trails the view, leans into the turn, overshoots a little and settles. In degrees.
    if (!have) lagX = lagY = lagVX = lagVY = strafe = 0;
    else {
        V3 was = Dir(toCam, lastF);                             // where the view pointed a moment ago
        if (was.z > 0.5f) { lagX += atan2f(was.x, was.z) * 57.3f * 0.45f; lagY += atan2f(was.y, was.z) * 57.3f * 0.45f; }
        for (float left = dt; left > 0; left -= 0.004f) {
            float h = left < 0.004f ? left : 0.004f;
            lagVX += (-130 * lagX - 13 * lagVX) * h; lagX += lagVX * h;
            lagVY += (-130 * lagY - 13 * lagVY) * h; lagY += lagVY * h;
        }
        lagX = lagX > 25 ? 25 : lagX < -25 ? -25 : lagX; lagY = lagY > 25 ? 25 : lagY < -25 ? -25 : lagY;
        float side = dt > 0.0005f && dist > 0 ? Dir(toCam, step).x / dt / 200 : 0;
        side = side > 1 ? 1 : side < -1 ? -1 : side;
        strafe += (side - strafe) * (1 - expf(-dt * 6));
    }
    float weight = g_inertia / 100.f;
    float swayX = 6 * tanhf(lagX * weight / 6), swayY = 4.5f * tanhf(lagY * weight / 4.5f);
    tilt += ((state == 3 ? 1.f : 0.f) - tilt) * (1 - expf(-dt * 7));

    Mat B = Bone(body, 4);                                      // upper body
    Mat T;
    if (state == 1 || state == 2) {
        // Weapon going away / coming out: hands and weapon move with the officer, down out of view and back
        if (!have) return;
        T = Mul(Inv(B), hold);
        if (haveGun) cur = Mul(Bone(gun, 0), T);
    } else {
        // The weapon stays in its place and the hands move around it (magazine change)
        const Shape* gs = GunShape(gun, muzzle);
        if (!gs) { have = false; return; }
        Mat pose = {{{gs->side.x, gs->up.x, gs->fwd.x}, {gs->side.y, gs->up.y, gs->fwd.y}, {gs->side.z, gs->up.z, gs->fwd.z}, {0, 0, 0}}};
        Mat want = Mul(pose, Turn(-g_tune[3] - 6 * tilt, g_tune[4] + 9 * tilt, g_tune[5] - 24 * tilt));
        // Rifles start at the shoulder; the shorter the weapon, the further out it is held
        float out = (22 - gs->length) / 8; out = out < 0 ? 0 : out > 1 ? 1 : out; shortGun = out;
        V3 at = {g_tune[0] + 0.4f * tilt - 1.2f * out, g_tune[1] + 2.0f * tilt + 0.9f * out, g_tune[2] + 5.0f * tilt + 13 * out};
        want.r[3] = at - Dir(want, gs->rear);
        cur = have ? Mix(cur, want, 1 - expf(-dt * 13)) : want;
        T = Mul(Inv(Bone(gun, 0)), cur);
        hold = Mul(B, T);
    }
    have = true; lastMe = me; lastEye = eye; lastF = cf;
    Mat T0 = T;
    {
        V3 at = {g_tune[0], g_tune[1], g_tune[2]};
        float w = moving * (1 + 1.0f * running) * g_move / 100, sw = stride * w, dip = (stride * stride - 0.4f) * w * (1 - 0.6f * running), run = running;
        Mat K = Turn(swayX + 2.1f * sw + g_run[0] * run, 1.6f * kick + swayY - 1.1f * dip + g_run[1] * run,
                     0.6f * kick - 0.7f * swayX - 1.5f * strafe * weight + 2.2f * sw + g_run[2] * run);
        K.r[3] = at - Dir(K, at) + V3{swayX * 0.13f - 0.3f * strafe * weight + 0.75f * sw + g_run[3] * run, swayY * 0.11f - 0.6f * dip + 0.12f * kick + (g_run[4] + -0.5f * shortGun) * run, -0.9f * kick + g_run[5] * run};
        T = Mul(T, K);
    }

    // Hand animations made for first person, where there are any for this weapon
    static Mat K; K = Mul({{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, hands::g_push}}, Mul(Inv(T0), T));
    const hands::Pose* hp = haveGun && muzzle >= 0 && rig->bones == 52 ? hands::Update(gun, item, state, g_seen, dt, muzzle) : (hands::Leave(), nullptr);

    if (g_vmLog == 2) {
        int magOn = -1; uint8_t** mt = haveGun ? At<uint8_t**>(gun.skin, 0x94) : nullptr;
        for (int i = 0; mt && i < At<int>(gun.skin, 0x98) && i < 100; i++) if (Readable(mt + i, 4) && Readable(mt[i], 0x38) && !_strnicmp((char*)mt[i], "MAG", 3)) magOn = mt[i][0x34] & 1;
        static char was[160]; char line[160];
        sprintf(line, "state %d slot %d gun %d %.6s muzzle %d hp %d clip %d mag %d", state, me[0x914], haveGun, haveGun ? (char*)gun.skin + 4 : "", muzzle >= 0, hp != nullptr, hands::g_now, magOn);
        if (strcmp(line, was)) { strcpy(was, line); Log("vmh %u %s t %.2f gun y %.1f", GetTickCount(), line, hands::g_t, hp ? hp->gun.r[3].y : 0.f); }
    }
    if (hp) K.r[3] = K.r[3] + V3{-1.0f, -3.4f, 1.0f} * running;      // (held further out: lower while running)
    int vw, vh; be::GetVirtualMode(&vw, &vh);
    g_cx = At<float>(R, 0x44); g_cy = At<float>(R, 0x48);
    g_f = g_cy / tanf((hp ? hands::g_fov : g_tune[6]) * 0.5f * 0.0174532925f);
    be::SaveState();
    be::SetViewport(0, 0, vw, vh, 0, 1);
    be::Clear(0, nullptr, D3DCLEAR_ZBUFFER, 0, 1, 0);
    static const uint32_t rs[][2] = {
        {D3DRENDERSTATE_ZENABLE, 1}, {D3DRENDERSTATE_ZWRITEENABLE, 1}, {D3DRENDERSTATE_ZFUNC, D3DCMP_LESSEQUAL}, {D3DRENDERSTATE_ALPHABLENDENABLE, 0},
        {D3DRENDERSTATE_ALPHATESTENABLE, 0}, {D3DRENDERSTATE_COLORKEYENABLE, 0}, {D3DRENDERSTATE_CULLMODE, D3DCULL_NONE}, {D3DRENDERSTATE_FILLMODE, D3DFILL_SOLID},
        {D3DRENDERSTATE_ZBIAS, 0}, {D3DRENDERSTATE_FOGENABLE, 0}, {D3DRENDERSTATE_SPECULARENABLE, 0}};
    for (auto& s : rs) be::SetRenderState6(s[0], s[1]);
    static const uint32_t ts[][3] = {
        {0, D3DTSS_COLOROP, D3DTOP_MODULATE}, {0, D3DTSS_COLORARG1, D3DTA_TEXTURE}, {0, D3DTSS_COLORARG2, D3DTA_DIFFUSE}, {0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1},
        {0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE}, {0, D3DTSS_TEXCOORDINDEX, 0}, {0, D3DTSS_ADDRESS, D3DTADDRESS_WRAP}, {0, D3DTSS_MAGFILTER, D3DTFG_LINEAR},
        {0, D3DTSS_MINFILTER, D3DTFN_LINEAR}, {0, D3DTSS_MIPFILTER, D3DTFP_NONE}, {1, D3DTSS_COLOROP, D3DTOP_DISABLE}, {1, D3DTSS_ALPHAOP, D3DTOP_DISABLE}};
    for (auto& s : ts) be::SetTextureStageState6(s[0], s[1], s[2]);
    be::SetTexture(1, nullptr, false);
    Light l = RoomLight(body, {eye.x, eye.y - 15, eye.z}, toCam);
    if (float m = flare::Mine()) { l.ambient = l.ambient + V3{0.42f, 0.33f, 0.19f} * m; }       // the flash on our own hands
    bool arms[200] = {};
    for (int i = rig->foreL; i <= rig->lastR; i++) if (i <= rig->lastL || i >= rig->foreR) arms[i] = true;
    Bend bend[2] = {{rig->foreL, rig->handL, {-g_elbow[0], g_elbow[1], g_elbow[2]}}, {rig->foreR, rig->handR, {g_elbow[3], g_elbow[4], g_elbow[5]}}};
    for (auto& b : bend) {
        V3 w = Pt(T, Bone(body, b.hand).r[3]), e = Pt(T, Bone(body, b.fore).r[3]);
        b.wrist = w; b.dir = Norm(b.shoulder - w);
        b.turn = Swing(Norm(e - w), b.dir, w);
    }
    g_tris[0] = g_tris[1] = g_notex = 0;
    if (hp) {
        T = Mul(hp->gunFromWorld, K);
        Mat back = Mul(Mul(Inv(K), hp->magazine), K);
        DrawSkin(body, K, l, hands::g_want, nullptr, hp->bone);
        DrawSkin(gun, T, l, nullptr, nullptr, nullptr, "MAG", &back);
    } else {
        DrawSkin(body, T, l, arms, bend);
        if (haveGun) DrawSkin(gun, T, l, nullptr, nullptr);
    }
    if (flash > 0) {
        if (muzzle >= 0 && (g_forceFlash || !Silenced(gun))) DrawFlash(gun, muzzle, T, 4.5f);
        flash -= dt;
    }
    be::RestoreState();
    LogOnce("vm", "viewmodel: drawing");
    if (g_say) {
        g_say = false;
        Log("vm: lag %.2f %.2f strafe %.2f dt %.4f", swayX, swayY, strafe, dt);
        V3 b = haveGun ? Pt(T, Bone(gun, 0).r[3]) : V3{0, 0, 0}, h = Pt(T, Bone(body, rig->handR).r[3]), e2 = Pt(T, Bone(body, rig->foreL).r[3]);
        Log("vm: shots %d, state %d gun %d at %.1f %.1f %.1f, right hand %.1f %.1f %.1f, left elbow %.1f %.1f %.1f, triangles %d + %d, no texture %d, f %.0f c %.0f %.0f", g_seen, state, haveGun, b.x, b.y, b.z, h.x, h.y, h.z, e2.x, e2.y, e2.z, g_tris[0], g_tris[1], g_notex, g_f, g_cx, g_cy);
        Log("vm: ambient %.2f %.2f %.2f key %.2f %.2f %.2f from %.2f %.2f %.2f", l.ambient.x, l.ambient.y, l.ambient.z, l.key.x, l.key.y, l.key.z, l.dir.x, l.dir.y, l.dir.z);
    }
}

void Tune(const char* s) {
    if (!strncmp(s, "id", 2)) { hands::g_id = true; return; }
    if (!strncmp(s, "hands", 5)) { sscanf(s + 5, "%d %f %f %f %f", &hands::g_on, &hands::g_fov, &hands::g_push.x, &hands::g_push.y, &hands::g_push.z); return; }
    if (!strncmp(s, "hold", 4)) { hands::g_stop = -1; hands::g_clipAsked = -1; sscanf(s + 4, "%d %f", &hands::g_clipAsked, &hands::g_stop); return; }
    if (!strncmp(s, "log", 3)) { g_vmLog = atoi(s + 3); return; }
    if (!strncmp(s, "fake", 4)) { sscanf(s + 4, "%d %f", &g_fake, &g_fakeStep); return; }
    if (!strncmp(s, "run", 3)) { sscanf(s + 3, "%f %f %f %f %f %f", g_run, g_run + 1, g_run + 2, g_run + 3, g_run + 4, g_run + 5); return; }
    if (!strncmp(s, "flash", 5)) { g_forceFlash = true; return; }
    g_say = true;
    float t[13]; int n = sscanf(s, "%f %f %f %f %f %f %f %f %f %f %f %f %f", t, t + 1, t + 2, t + 3, t + 4, t + 5, t + 6, t + 7, t + 8, t + 9, t + 10, t + 11, t + 12);
    for (int i = 0; i < n; i++) (i < 7 ? g_tune[i] : g_elbow[i - 7]) = t[i];
}
void Init() {
    g_vm.on = IniInt("Viewmodel", "Show", 0);
    g_move = IniInt("Viewmodel", "WalkMotion", 100); if (g_move < 0) g_move = 0; if (g_move > 200) g_move = 200;
    g_lower = IniInt("Viewmodel", "LowerWhenRunning", 1);
    g_inertia = IniInt("Viewmodel", "Inertia", 100); if (g_inertia < 0) g_inertia = 0; if (g_inertia > 200) g_inertia = 200;
    hands::Init();
    const uint8_t* f = (const uint8_t*)0x5744c0;                 // (0xe9: another mod hooked it, still callable)
    if (!Readable(f, 0x20) || (*f != 0xe9 && memcmp(f, "\x83\xec\x34\x56\x8b\x74\x24\x3c", 8)) || memcmp(f + 8, "\x57\x8b\xf9\x85\xf6", 5)) {
        Log("viewmodel: this swat.exe build is not recognised - off");
        return;
    }
    be::SetWorldCallback(Draw);
}

}  // namespace vm
