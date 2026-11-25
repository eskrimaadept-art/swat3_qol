// Small vector / matrix helpers for the ragdoll.
// Simulation math is ordinary column-vector math in world space (units: inches, y up).
// The game stores a bone matrix as 12 floats: three axis rows, then the position. A point p in
// the bone's space lands at p.x*r[0] + p.y*r[1] + p.z*r[2] + t ("row vector" convention).
#pragma once
#ifndef RAG_HARNESS
#include <math.h>
#endif

// float maths through the double functions msvcrt has
static inline float Sqrt(float x) { return __builtin_sqrtf(x); }
static inline float Sin(float x) { return (float)sin(x); }
static inline float Cos(float x) { return (float)cos(x); }
static inline float Acos(float x) { return (float)acos(x < -1 ? -1 : x > 1 ? 1 : x); }
static inline float Atan2(float y, float x) { return (float)atan2(y, x); }
static inline float Pow(float a, float b) { return (float)pow(a, b); }
static inline float Fabs(float x) { return x < 0 ? -x : x; }
static inline float Fmax(float a, float b) { return a > b ? a : b; }
static inline float Fmin(float a, float b) { return a < b ? a : b; }

struct V3 {
    float x, y, z;
    constexpr V3() : x(0), y(0), z(0) {}
    constexpr V3(float a, float b, float c) : x(a), y(b), z(c) {}
    V3 operator+(const V3& o) const { return V3(x + o.x, y + o.y, z + o.z); }
    V3 operator-(const V3& o) const { return V3(x - o.x, y - o.y, z - o.z); }
    V3 operator*(float s) const { return V3(x * s, y * s, z * s); }
    V3 operator-() const { return V3(-x, -y, -z); }
    V3& operator+=(const V3& o) { x += o.x; y += o.y; z += o.z; return *this; }
    V3& operator-=(const V3& o) { x -= o.x; y -= o.y; z -= o.z; return *this; }
    V3& operator*=(float s) { x *= s; y *= s; z *= s; return *this; }
    float operator[](int i) const { return i == 0 ? x : i == 1 ? y : z; }
};
static inline float Dot(const V3& a, const V3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline V3 Cross(const V3& a, const V3& b) { return V3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
static inline float Len(const V3& a) { return Sqrt(Dot(a, a)); }
static inline V3 Norm(const V3& a, const V3& fallback = V3(1, 0, 0)) { float l = Len(a); return l > 1e-6f ? a * (1.0f / l) : fallback; }
static inline bool Finite(const V3& a) { return Fabs(a.x) < 1e7f && Fabs(a.y) < 1e7f && Fabs(a.z) < 1e7f; }

// Rotation as a unit quaternion
struct Q {
    float w, x, y, z;
    constexpr Q() : w(1), x(0), y(0), z(0) {}
    Q(float W, float X, float Y, float Z) : w(W), x(X), y(Y), z(Z) {}
};
static inline Q Mul(const Q& a, const Q& b) {
    return Q(a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z, a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
             a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x, a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w);
}
static inline Q Conj(const Q& a) { return Q(a.w, -a.x, -a.y, -a.z); }
static inline Q Normalize(const Q& a) {
    float l = Sqrt(a.w * a.w + a.x * a.x + a.y * a.y + a.z * a.z);
    return l > 1e-9f ? Q(a.w / l, a.x / l, a.y / l, a.z / l) : Q();
}
static inline Q AxisAngle(const V3& axisUnit, float ang) {
    float s = Sin(ang * 0.5f);
    return Q(Cos(ang * 0.5f), axisUnit.x * s, axisUnit.y * s, axisUnit.z * s);
}
static inline V3 Rot(const Q& q, const V3& v) {
    V3 u(q.x, q.y, q.z);
    V3 t = Cross(u, v) * 2.0f;
    return v + t * q.w + Cross(u, t);
}
// Smallest rotation turning direction a into direction b (both unit)
static inline Q Swing(const V3& a, const V3& b) {
    float d = Dot(a, b);
    if (d > 0.99999f) return Q();
    if (d < -0.99999f) {
        V3 axis = Cross(a, V3(1, 0, 0));
        if (Len(axis) < 0.1f) axis = Cross(a, V3(0, 1, 0));
        return AxisAngle(Norm(axis), 3.14159265f);
    }
    V3 c = Cross(a, b);
    return Normalize(Q(1 + d, c.x, c.y, c.z));
}

// Part of a rotation (k = 0..1 of its angle)
static inline Q Partial(const Q& q0, float k) {
    Q q = q0.w < 0 ? Q(-q0.w, -q0.x, -q0.y, -q0.z) : q0;
    float s = Sqrt(q.x * q.x + q.y * q.y + q.z * q.z);
    if (s < 1e-7f) return Q();
    float ang = 2 * Atan2(s, q.w) * k;
    return AxisAngle(V3(q.x / s, q.y / s, q.z / s), ang);
}

// The game's 12-float bone matrix
struct Xf {
    V3 r[3];   // axis rows
    V3 t;      // position
};
static inline V3 XPoint(const Xf& m, const V3& p) { return m.r[0] * p.x + m.r[1] * p.y + m.r[2] * p.z + m.t; }
static inline V3 XDir(const Xf& m, const V3& p) { return m.r[0] * p.x + m.r[1] * p.y + m.r[2] * p.z; }
// a then b: p * a * b
static inline Xf XMul(const Xf& a, const Xf& b) {
    Xf c;
    for (int i = 0; i < 3; i++) c.r[i] = XDir(b, a.r[i]);
    c.t = XPoint(b, a.t);
    return c;
}
static inline float XDet(const Xf& m) { return Dot(m.r[0], Cross(m.r[1], m.r[2])); }
static inline bool XInverse(const Xf& m, Xf* out) {
    // rows of the inverse 3x3 = columns of the adjugate / det, for the row-vector convention
    float det = XDet(m);
    if (Fabs(det) < 1e-8f) return false;
    float id = 1.0f / det;
    V3 c0 = Cross(m.r[1], m.r[2]) * id, c1 = Cross(m.r[2], m.r[0]) * id, c2 = Cross(m.r[0], m.r[1]) * id;
    // M^-1 has columns c0, c1, c2 (as the inverse of the matrix whose rows are r0, r1, r2)
    Xf inv;
    inv.r[0] = V3(c0.x, c1.x, c2.x);
    inv.r[1] = V3(c0.y, c1.y, c2.y);
    inv.r[2] = V3(c0.z, c1.z, c2.z);
    inv.t = -XDir(inv, m.t);
    *out = inv;
    return true;
}
// Rotate a bone's axes by a world rotation (keeps its position)
static inline Xf XRotate(const Xf& m, const Q& q) {
    Xf o = m;
    for (int i = 0; i < 3; i++) o.r[i] = Rot(q, m.r[i]);
    return o;
}
static inline float XDiff(const Xf& a, const Xf& b) {
    float e = 0;
    for (int i = 0; i < 3; i++) { float d = Len(a.r[i] - b.r[i]); if (d > e) e = d; }
    float d = Len(a.t - b.t) * 0.05f;   // positions: 1 unit off counts like 0.05 of an axis
    return d > e ? d : e;
}
