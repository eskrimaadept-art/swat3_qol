// The pictures for wounds and blood (gore.cpp), drawn here so that no image files are needed.
#pragma once
#include <math.h>
#include <stdint.h>

namespace gore_art {
inline float Hash(int x, int y, int s) {
    uint32_t h = (uint32_t)(x * 374761393 + y * 668265263 + s * 2147483647 + s * 69069);
    h = (h ^ (h >> 13)) * 1274126177u; h ^= h >> 16;
    return (h & 0xffff) / 65535.f;
}
inline float Smooth(float a, float b, float x) { x = (x - a) / (b - a); x = x < 0 ? 0 : x > 1 ? 1 : x; return x * x * (3 - 2 * x); }
inline float Noise(float x, float y, int s) {
    int ix = (int)floorf(x), iy = (int)floorf(y); float fx = x - ix, fy = y - iy;
    fx = fx * fx * (3 - 2 * fx); fy = fy * fy * (3 - 2 * fy);
    float a = Hash(ix, iy, s), b = Hash(ix + 1, iy, s), c = Hash(ix, iy + 1, s), d = Hash(ix + 1, iy + 1, s);
    return (a + (b - a) * fx) * (1 - fy) + (c + (d - c) * fx) * fy;
}
inline float Fbm(float x, float y, int s) { return Noise(x, y, s) * 0.55f + Noise(x * 2.1f, y * 2.1f, s + 7) * 0.3f + Noise(x * 4.3f, y * 4.3f, s + 13) * 0.15f; }
inline void Put(uint8_t* p, float r, float g, float b, float a) {        // BGRA, 0..1
    auto c = [](float v) { return (uint8_t)(v < 0 ? 0 : v > 1 ? 255 : v * 255 + 0.5f); };
    p[0] = c(b); p[1] = c(g); p[2] = c(r); p[3] = c(a);
}

// A bullet wound: ragged dark hole, torn rim, and a stain soaked as far as "grown" (0..1).
inline void Wound(uint8_t* out, int n, int seed, bool exit, float grown) {
    float hole = exit ? 0.085f : 0.045f, rim = hole + (exit ? 0.055f : 0.028f), stain = (exit ? 0.15f : 0.085f) + grown * (exit ? 0.16f : 0.17f);
    float ox = (Hash(1, 9, seed) - 0.5f) * 0.10f * grown, oy = (Hash(2, 9, seed) - 0.5f) * 0.10f * grown;   // it does not spread evenly
    for (int y = 0; y < n; y++) for (int x = 0; x < n; x++) {
        float u = (x + 0.5f) / n - 0.5f, v = (y + 0.5f) / n - 0.5f, d = sqrtf(u * u + v * v);
        float wide = Fbm(u * 5 + 20, v * 5 + 20, seed) - 0.5f, fine = Fbm(u * 17 + 40, v * 17 + 40, seed + 5), thread = Noise(u * 46 + 60, v * 46 + 60, seed + 9);
        float ds = sqrtf((u - ox) * (u - ox) + (v - oy) * (v - oy)) + wide * (0.05f + 0.17f * grown) + (fine - 0.5f) * 0.055f + (thread - 0.5f) * 0.012f;
        float soak = 1 - Smooth(stain * 0.80f, stain * 1.10f, ds);
        float edge = Smooth(stain * 0.45f, stain * 0.95f, ds);              // dries darker at the edge
        float a = soak * (0.86f + 0.12f * fine), r = 0.33f - 0.09f * fine - 0.07f * edge, g = 0.014f, b = 0.014f;
        for (int k = 0; k < (exit ? 20 : 8); k++) {                         // spatter around it
            float sa = Hash(k, 1, seed) * 6.2832f, q0 = Hash(k, 2, seed), sr = (exit ? 0.20f : 0.13f) + q0 * q0 * 0.24f, h = Hash(k, 3, seed), rad = 0.004f + h * h * h * (exit ? 0.020f : 0.011f);
            float du = u - cosf(sa) * sr, dv = v - sinf(sa) * sr, along = du * cosf(sa) + dv * sinf(sa), across = -du * sinf(sa) + dv * cosf(sa);
            float q = sqrtf(along * along * (0.25f + 0.6f * Hash(k, 4, seed)) + across * across) + (thread - 0.5f) * 0.006f, sp = (1 - Smooth(rad * 0.6f, rad * 1.2f, q)) * 0.85f;
            if (sp > a) { a = sp; r = 0.30f; }
        }
        float dh = d + wide * (exit ? 0.14f : 0.045f) + (fine - 0.5f) * (exit ? 0.075f : 0.030f);
        float raw = 1 - Smooth(rim * 0.72f, rim * 1.05f, dh);               // torn, wet
        float tone = 0.30f + 0.26f * Smooth(0.35f, 0.65f, thread * 0.5f + fine * 0.5f);
        r += (tone - r) * raw * 0.9f; g += 0.035f * raw * fine; b += 0.03f * raw * fine; if (raw > a) a = raw;
        float in = 1 - Smooth(hole * 0.72f, hole * 1.02f, dh);              // the hole
        r += (0.035f - r) * in; g += (0.003f - g) * in; b += (0.003f - b) * in; if (in > a) a = in;
        float glint = Smooth(0.60f, 0.78f, thread) * raw * (1 - in) * (v < 0 ? 0.25f : 1) * 0.16f;
        Put(out + (y * n + x) * 4, r + glint, g + glint * 0.55f, b + glint * 0.55f, a * (1 - Smooth(0.44f, 0.49f, d)));
    }
}
// Soft puff of fine droplets
inline void Mist(uint8_t* out, int n, int seed) {
    for (int y = 0; y < n; y++) for (int x = 0; x < n; x++) {
        float u = (x + 0.5f) / n - 0.5f, v = (y + 0.5f) / n - 0.5f, d = sqrtf(u * u + v * v) * 2;
        float f = Fbm(u * 7 + 20, v * 7 + 20, seed), a = (1 - Smooth(0.15f, 0.95f, d)) * Smooth(0.28f, 0.75f, f);
        float dots = Smooth(0.66f, 0.76f, Fbm(u * 26 + 50, v * 26 + 50, seed + 2)) * (1 - Smooth(0.5f, 0.95f, d));
        a = a * 0.40f + dots * 0.62f;
        Put(out + (y * n + x) * 4, 0.42f + 0.10f * f, 0.02f, 0.02f, a);
    }
}
// A flying drop: a stretched blob with bits torn off
inline void Drop(uint8_t* out, int n, int seed) {
    float t = Hash(3, 3, seed) * 6.2832f, ct = cosf(t), st = sinf(t);
    for (int y = 0; y < n; y++) for (int x = 0; x < n; x++) {
        float u = (x + 0.5f) / n - 0.5f, v = (y + 0.5f) / n - 0.5f, p = u * ct + v * st, q = -u * st + v * ct;
        float w = (Fbm(u * 9 + 20, v * 9 + 20, seed) - 0.5f) * 0.16f;
        float thick = 0.13f * (1 - Smooth(-0.1f, 0.42f, p)) + 0.018f, d = (sqrtf((p < -0.12f ? (p + 0.12f) * (p + 0.12f) : 0) + q * q) + w * 0.6f) / thick;
        if (p > 0.40f) d = 2;
        for (int k = 0; k < 5; k++) {
            float cu = (Hash(k, 5, seed) - 0.5f) * 0.8f, cv = (Hash(k, 6, seed) - 0.5f) * 0.8f, r = 0.018f + 0.035f * Hash(k, 7, seed);
            float e = sqrtf((u - cu) * (u - cu) + (v - cv) * (v - cv)) / r; if (e < d) d = e;
        }
        Put(out + (y * n + x) * 4, 0.36f + 0.5f * w, 0.012f, 0.012f, (1 - Smooth(0.7f, 1.1f, d)) * 0.94f);
    }
}
}
