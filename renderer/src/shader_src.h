// HLSL for the D3D11 backend: one vertex shader for DirectX 6 screen-space vertices and one "uber"
// pixel shader emulating two texture stages, alpha test, specular and fog.
#pragma once
// Post effects (see WorldDone and Present in backend_d3d11.cpp)
static const char kPostSrc[] = R"HLSL(
cbuffer Post : register(b0) {
    float4 g_a;      // render-target width, height, sharpening 0..1, -
    float4 g_b;      // contrast, saturation, 1 / gamma, -
    float4 g_c;      // offset of the picture on the output, x, y
};
Texture2D<float4> g_t0 : register(t0);
SamplerState g_lin : register(s0);

float4 At(int2 p) { return g_t0.Load(int3(clamp(p, int2(0, 0), int2(g_a.xy) - 1), 0)); }
float Luma(float3 c) { return dot(c, float3(0.299, 0.587, 0.114)); }

// Edge smoothing. The slope of the brightness over the 3x3 pixels around says which way an edge runs; the
// picture is averaged a little way along it, never across it. The clearer the edge, the more of that average
// is used, and the result stays within the colours found around the pixel.
float4 PSEdges(float4 sp : SV_Position) : SV_Target {
    int2 ip = int2(sp.xy);
    float4 m = At(ip);
    float3 lo = m.rgb, hi = m.rgb;
    float2 slope = 0;
    [unroll] for (int y = -1; y <= 1; y++) [unroll] for (int x = -1; x <= 1; x++) {
        float3 c = At(ip + int2(x, y)).rgb;
        lo = min(lo, c); hi = max(hi, c);
        slope += float2(x, y) * (Luma(c) / (1 + abs(x) + abs(y)));     // straight neighbours count more than corners
    }
    float steep = length(slope);
    float much = smoothstep(0.04, 0.16, steep / (0.25 + Luma(hi)));
    if (much <= 0) return m;
    float2 along = float2(-slope.y, slope.x) / steep;
    float slant = min(abs(along.x), abs(along.y));                  // nearly level edges have long steps: look further
    float reach = lerp(3.0, 1.0, saturate(slant * 2.5));
    float2 px = 1.0 / g_a.xy;
    float3 sum = m.rgb * 2; float w = 2;
    [unroll] for (int k = 1; k <= 3; k++) {
        float2 o = along * (reach * k / 3.0) * px; float f = 1.5 - 0.35 * k;
        sum += (g_t0.SampleLevel(g_lin, sp.xy * px + o, 0).rgb + g_t0.SampleLevel(g_lin, sp.xy * px - o, 0).rgb) * f; w += 2 * f;
    }
    return float4(lerp(m.rgb, clamp(sum / w, lo, hi), much), m.a);
}

// Sharpening that never goes beyond the brightness already around a pixel (no halos)
float4 PSSharpen(float4 sp : SV_Position) : SV_Target {
    int2 ip = int2(sp.xy);
    float4 m = At(ip);
    float3 n = At(ip + int2(0, -1)).rgb, s = At(ip + int2(0, 1)).rgb, w = At(ip + int2(-1, 0)).rgb, e = At(ip + int2(1, 0)).rgb;
    float3 lo = min(m.rgb, min(min(n, s), min(w, e))), hi = max(m.rgb, max(max(n, s), max(w, e)));
    float3 room = smoothstep(0.0, 0.2, lo) * smoothstep(0.0, 0.2, 1.0 - hi) * (0.9 - 0.8 * smoothstep(0.1, 0.45, hi - lo));   // less near black or white and at strong edges
    float3 o = m.rgb + (m.rgb - (n + s + w + e) * 0.25) * room * g_a.z * 2.0;
    return float4(clamp(o, lo * 0.9, min(hi * 1.1, 1.0)), m.a);
}

float4 PSGrade(float4 sp : SV_Position) : SV_Target {
    float3 c = g_t0.Load(int3(int2(sp.xy - g_c.xy), 0)).rgb;
    c = pow(saturate(c), g_b.z);
    c = (c - 0.5) * g_b.x + 0.5;
    c = lerp(Luma(c).xxx, c, g_b.y);
    return float4(saturate(c), 1);
}
)HLSL";

static const char kShaderSrc[] = R"HLSL(
cbuffer Frame : register(b0) {
    float4 g_vp;         // viewport x, y, width, height (render-target pixels)
    float4 g_fogColor;
    float4 g_fogParams;  // start, end, density, alpha reference (0..1)
    float4 g_tfactor;
    int4   g_s0;         // stage 0: colour op, colour arg1, colour arg2, alpha op
    int4   g_s0b;        //          alpha arg1, alpha arg2, texcoord index, muzzle flashes
    int4   g_s1;         // stage 1, same layout
    int4   g_s1b;
    int4   g_misc;       // alpha test func (0 = off, else D3DCMP 1..8), fog mode (0 off, 1 vertex, 2 exp, 3 exp2, 4 linear), specular add,
                         // sharp scaling of stage 0 (output pixels per texel x 1000, 0 = off)
    float4 g_l0;         // flashlight: position in camera space, brightness (0 = off)
    float4 g_l1;         //             direction, camera distance per unit of depth
    float4 g_l2;         //             screen centre, camera x and y per pixel and unit of depth
};
cbuffer Flash : register(b1) {
    float4 g_f[4];       // muzzle flashes: position in camera space, brightness
    float4 g_toWorld[3]; // camera -> world directions
};
Texture2D<float> g_reach : register(t2);   // how far each flash can shine
Texture2D    g_t0 : register(t0);
Texture2D    g_t1 : register(t1);
SamplerState g_smp0 : register(s0);
SamplerState g_smp1 : register(s1);

struct VSIn  { float4 pos : POSITION; float4 dif : COLOR0; float4 spec : COLOR1; float2 uv0 : TEXCOORD0; float2 uv1 : TEXCOORD1; };
struct VSOut { float4 pos : SV_Position; float4 dif : COLOR0; float4 spec : COLOR1; float2 uv0 : TEXCOORD0; float2 uv1 : TEXCOORD1; float lin : TEXCOORD2; };
// second output: distance from the camera (for ambient occlusion); written only by solid 3D drawing
struct PSOut { float4 c : SV_Target0; float lin : SV_Target1; };

// Vertices arrive in DirectX 6 screen space: x, y in pixels (pixel centres on integers), z the
// depth value, w the reciprocal of the homogeneous w.
// 1999 hardware rasterised these exactly where they are: no clipping against the near/far planes
// (depth saturates) and no rejection of a negative w. SWAT 3 relies on that: mirror reflections
// are drawn with z slightly above 1 and negative reciprocal w. So only the magnitude of w is used
// (it weights the perspective-correct interpolation), and depth clipping is off (depth clamps).
VSOut VSMain(VSIn i) {
    VSOut o;
    float w = 1.0;
    float rhw = abs(i.pos.w);
    if (rhw > 0.0000001) w = 1.0 / rhw;
    float x = (i.pos.x + 0.5 - g_vp.x) / g_vp.z * 2.0 - 1.0;
    float y = 1.0 - (i.pos.y + 0.5 - g_vp.y) / g_vp.w * 2.0;
    o.pos = float4(x * w, y * w, i.pos.z * w, w);
    o.dif = i.dif;
    o.spec = i.spec;
    o.uv0 = i.uv0;
    o.uv1 = i.uv1;
    o.lin = w;            // interpolated in perspective, this is the true distance at each pixel
    return o;
}

float4 PickArg(int a, float4 cur, float4 tex, float4 dif, float4 spec) {
    int sel = a & 15;
    float4 v = dif;
    if (sel == 1) v = cur;
    else if (sel == 2) v = tex;
    else if (sel == 3) v = g_tfactor;
    else if (sel == 4) v = spec;
    if ((a & 16) != 0) v = float4(1.0, 1.0, 1.0, 1.0) - v;
    if ((a & 32) != 0) v = v.aaaa;
    return v;
}

float4 Combine(int op, float4 a1, float4 a2, float4 cur, float4 tex, float4 dif) {
    float4 r = a1;
    if (op == 3) r = a2;
    else if (op == 4) r = a1 * a2;
    else if (op == 5) r = a1 * a2 * 2.0;
    else if (op == 6) r = a1 * a2 * 4.0;
    else if (op == 7) r = a1 + a2;
    else if (op == 8) r = a1 + a2 - 0.5;
    else if (op == 9) r = (a1 + a2 - 0.5) * 2.0;
    else if (op == 10) r = a1 - a2;
    else if (op == 11) r = a1 + a2 - a1 * a2;
    else if (op == 12) r = lerp(a2, a1, dif.a);
    else if (op == 13) r = lerp(a2, a1, tex.a);
    else if (op == 14) r = lerp(a2, a1, g_tfactor.a);
    else if (op == 15) r = a1 + a2 * (1.0 - tex.a);
    else if (op == 16) r = lerp(a2, a1, cur.a);
    return saturate(r);
}

// "Sharp bilinear": each texel is drawn as a crisp block; only the one output pixel where two
// texels meet is blended. Scaled 2D art and text keep even, sharp shapes at any scale.
float2 SharpUV(Texture2D t, float2 uv, float k) {
    float w, h;
    t.GetDimensions(w, h);
    float2 size = float2(w, h);
    float2 texel = uv * size;
    float2 fl = floor(texel);
    float2 cd = (texel - fl) - 0.5;
    float range = 0.5 - 0.5 / k;
    float2 f = (cd - clamp(cd, -range, range)) * k + 0.5;
    return (fl + f) / size;
}

// Light of the flashlight on a surface seen at this pixel: P where it is, N where it faces (camera space)
float3 Torch(float3 P, float3 N) {
    float3 L = P - g_l0.xyz;
    float d = max(length(L), 1.0);
    L /= d;
    float a = degrees(acos(clamp(dot(L, g_l1.xyz), -1.0, 1.0)));     // away from the middle of the beam
    float core = 1.0 - smoothstep(3.0, 10.5, a);
    float ring = exp(-(a - 10.0) * (a - 10.0) * 0.6) * 0.10;         // the reflector's edge
    float spill = (1.0 - smoothstep(10.0, 27.0, a)) * 0.20;
    float fall = 1.0 / (1.0 + (d / 420.0) * (d / 420.0)) * (1.0 - smoothstep(1800.0, 2600.0, d));
    float lit = 0.25 + 0.75 * saturate(dot(N, -L));                  // rough surfaces, and the models are coarse
    return float3(1.0, 0.97, 0.88) * ((core + ring + spill) * fall * lit * g_l0.w);
}

// Does the light of flash i get as far as d in this direction (world)? Soft: the four nearest measured directions.
float Reach(int i, float3 w, float d) {
    w /= abs(w.x) + abs(w.y) + abs(w.z);
    float2 o = w.xy;
    if (w.z < 0) o = (1.0 - abs(w.yx)) * float2(w.x < 0 ? -1.0 : 1.0, w.y < 0 ? -1.0 : 1.0);
    float2 t = clamp((o * 0.5 + 0.5) * 24.0 - 0.5, 0.0, 22.999);
    int2 c = int2(t); float2 f = t - c; c.y += i * 24;
    float4 r = float4(g_reach.Load(int3(c, 0)), g_reach.Load(int3(c + int2(1, 0), 0)), g_reach.Load(int3(c + int2(0, 1), 0)), g_reach.Load(int3(c + int2(1, 1), 0)));
    r = step(d, r);
    return lerp(lerp(r.x, r.y, f.x), lerp(r.z, r.w, f.x), f.y);
}
// Light of muzzle flashes
float3 Flashes(float3 P, float3 N) {
    float sum = 0;
    [unroll] for (int i = 0; i < 4; i++) {
        float3 L = P - g_f[i].xyz;
        float d = max(length(L), 1.0);
        L /= d;
        float face = saturate(dot(N, -L) * 0.85 + 0.15);               // (the models are coarse)
        float v = g_f[i].w * face / (1.0 + (d / 110.0) * (d / 110.0)) * (1.0 - smoothstep(380.0, 650.0, d));
        [branch] if (v > 0.002) {
            float3 w = float3(dot(g_toWorld[0].xyz, L), dot(g_toWorld[1].xyz, L), dot(g_toWorld[2].xyz, L));
            sum += v * Reach(i, w, d - 5.0 - 0.15 * d / max(face, 0.15));     // (one measured direction covers a wide patch of a wall seen at an angle)
        }
    }
    return float3(1.0, 0.80, 0.48) * sum;
}

PSOut PSMain(VSOut i) {
    float3 torch = 0;
    if (g_l0.w > 0 || g_s0b.w > 0) {
        float3 P = float3((i.pos.x - 0.5 - g_l2.x) * g_l2.z, (g_l2.y - i.pos.y + 0.5) * g_l2.w, g_l1.w) * i.lin;
        float3 N = cross(ddx(P), ddy(P));
        N = normalize(N + float3(0, 0, -1e-9));
        if (dot(N, P) > 0) N = -N;
        if (g_l0.w > 0) torch = Torch(P, N);
        if (g_s0b.w > 0) torch += Flashes(P, N);
    }
    float2 c0 = i.uv0;
    if (g_s0b.z == 1) c0 = i.uv1;
    float2 c1 = i.uv1;
    if (g_s1b.z == 0) c1 = i.uv0;
    if (g_misc.w > 1000) c0 = SharpUV(g_t0, c0, g_misc.w / 1000.0);
    float4 t0 = g_t0.Sample(g_smp0, c0);
    float4 t1 = g_t1.Sample(g_smp1, c1);
    float4 dif = i.dif;
    float4 spec = i.spec;
    float4 cur = dif;

    if (g_s0.x != 1) {
        float4 c = Combine(g_s0.x, PickArg(g_s0.y, cur, t0, dif, spec), PickArg(g_s0.z, cur, t0, dif, spec), cur, t0, dif);
        float4 a = cur;
        if (g_s0.w != 1) a = Combine(g_s0.w, PickArg(g_s0b.x, cur, t0, dif, spec), PickArg(g_s0b.y, cur, t0, dif, spec), cur, t0, dif);
        cur = float4(c.rgb, a.a);
        if (g_s1.x != 1) {
            float4 c2 = Combine(g_s1.x, PickArg(g_s1.y, cur, t1, dif, spec), PickArg(g_s1.z, cur, t1, dif, spec), cur, t1, dif);
            float4 a2 = cur;
            if (g_s1.w != 1) a2 = Combine(g_s1.w, PickArg(g_s1b.x, cur, t1, dif, spec), PickArg(g_s1b.y, cur, t1, dif, spec), cur, t1, dif);
            cur = float4(c2.rgb, a2.a);
        }
    }

    int af = g_misc.x;
    if (af != 0) {
        float a8 = floor(cur.a * 255.0 + 0.5);
        float r8 = floor(g_fogParams.w * 255.0 + 0.5);
        bool keep = true;
        if (af == 1) keep = false;
        else if (af == 2) keep = a8 < r8;
        else if (af == 3) keep = a8 == r8;
        else if (af == 4) keep = a8 <= r8;
        else if (af == 5) keep = a8 > r8;
        else if (af == 6) keep = a8 != r8;
        else if (af == 7) keep = a8 >= r8;
        if (!keep) discard;
    }

    if (g_misc.z != 0) cur.rgb = saturate(cur.rgb + spec.rgb);
    if (g_l0.w > 0 || g_s0b.w > 0) { float3 b = saturate(t0.rgb * torch); cur.rgb = cur.rgb + b - cur.rgb * b; }

    int fm = g_misc.y;
    if (fm != 0) {
        float f = spec.a;
        float d = i.pos.z;
        if (fm == 2) f = exp(-g_fogParams.z * d);
        else if (fm == 3) f = exp(-(g_fogParams.z * d) * (g_fogParams.z * d));
        else if (fm == 4) f = (g_fogParams.y - d) / max(g_fogParams.y - g_fogParams.x, 0.000001);
        cur.rgb = lerp(g_fogColor.rgb, cur.rgb, saturate(f));
    }
    PSOut o;
    o.c = cur;
    o.lin = i.lin;
    return o;
}
)HLSL";

// Ambient occlusion: soft shading where surfaces meet (corners, under furniture, around bodies).
// Works only from what is on screen: the distance of every pixel from the camera (written by
// the solid 3D drawing) and the game's projection give each pixel's position in the room.
static const char kAOSrc[] = R"HLSL(
cbuffer AO : register(b0) {
    float4 g_proj;   // focal length x, y and centre x, y, in render-target pixels
    float4 g_par;    // radius (world units), strength, render-target width, height
};
Texture2D<float> g_t0 : register(t0);
Texture2D<float> g_t1 : register(t1);

float4 VSFull(uint id : SV_VertexID) : SV_Position {
    float2 uv = float2((id << 1) & 2, id & 2);
    return float4(uv * float2(2, -2) + float2(-1, 1), 0, 1);
}

float3 ViewPos(float2 p, float d) { return float3((p.x - g_proj.z) / g_proj.x * d, (g_proj.w - p.y) / g_proj.y * d, d); }
float Lin(int2 p) {
    if (p.x < 0 || p.y < 0 || p.x >= (int)g_par.z || p.y >= (int)g_par.w) return 0;
    return g_t0.Load(int3(p, 0));
}

float PSAO(float4 sp : SV_Position) : SV_Target {
    int2 ip = int2(sp.xy);
    float d = Lin(ip);
    if (d <= 0.5) return 1;
    float2 c = float2(ip) + 0.5;
    float3 P = ViewPos(c, d);
    float dl = Lin(ip + int2(-1, 0)), dr = Lin(ip + int2(1, 0)), du = Lin(ip + int2(0, -1)), dd = Lin(ip + int2(0, 1));
    // surface direction from the neighbour on the same surface (the nearer one in distance)
    float3 ex = (abs(dl - d) < abs(dr - d) && dl > 0.5) ? P - ViewPos(c + float2(-1, 0), dl) : ViewPos(c + float2(1, 0), dr) - P;
    float3 ey = (abs(du - d) < abs(dd - d) && du > 0.5) ? P - ViewPos(c + float2(0, -1), du) : ViewPos(c + float2(0, 1), dd) - P;
    float3 N = cross(ex, ey);
    if (dot(N, N) < 1e-12) return 1;
    N = normalize(N);
    if (dot(N, P) > 0) N = -N;               // facing the camera
    float rad = g_par.x;
    float rpx = min(rad * g_proj.x / d, g_par.z * 0.12);
    if (rpx < 2) return 1;
    float noise = frac(52.9829189 * frac(dot(sp.xy, float2(0.06711056, 0.00583715))));
    float sum = 0;
    const int K = 12;
    [unroll] for (int k = 0; k < K; k++) {
        float t = (k + 0.5) / K;
        float a = (k + noise) * 2.39996323 + noise * 6.2831853;
        float2 q = c + float2(cos(a), sin(a)) * (sqrt(t) * rpx);
        float dq = Lin(int2(q));
        if (dq <= 0.5) continue;
        float3 v = ViewPos(floor(q) + 0.5, dq) - P;
        float vv = dot(v, v);
        float fall = saturate(1 - vv / (rad * rad));
        sum += fall * max(0, dot(v, N) * rsqrt(vv + 1e-4) - 0.1);
    }
    return saturate(1 - g_par.y * 3.0 * sum / K);
}

// Smooths the speckle of PSAO without spreading it across edges, then darkens the picture by it
float4 PSAOApply(float4 sp : SV_Position) : SV_Target {
    int2 ip = int2(sp.xy);
    float d = g_t1.Load(int3(ip, 0));
    if (d <= 0.5) return 1;
    float sum = 0, wsum = 0;
    [unroll] for (int y = -2; y <= 1; y++)
        [unroll] for (int x = -2; x <= 1; x++) {
            int2 q = ip + int2(x, y);
            q = clamp(q, int2(0, 0), int2(g_par.z - 1, g_par.w - 1));
            float dq = g_t1.Load(int3(q, 0));
            float w = dq > 0.5 ? saturate(1 - abs(dq - d) / (0.05 * d + 1)) : 0;
            sum += g_t0.Load(int3(q, 0)) * w;
            wsum += w;
        }
    float ao = wsum > 0 ? sum / wsum : 1;
    return float4(ao, ao, ao, 1);
}
)HLSL";
