// Flashlight: the game's own is a soft patch added to the light of the wall ahead. This shines a beam
// instead: the pixel shader lights every solid surface in its cone, from the weapon forwards, using
// the surface's own texture, direction and distance. The game still decides when it is on.
#include "qol.h"
#include <math.h>

namespace torch {

int g_on;
static be::Spot g_spot;
static bool g_lit;

static uint8_t* GameLight(uint8_t* me, const float eye[3]) {    // the game's flashlight that starts at our eyes
    uint8_t* wraps = *(uint8_t**)(me + 0x2dc); int nw = *(int*)(me + 0x2e0);
    uint8_t* e = QolEngine();
    if (nw < 1 || nw > 16 || !Readable(wraps, 0x38) || !e) return nullptr;
    int cur = *(int*)(wraps + 0x28); if (cur < 0 || cur > 3) return nullptr;
    uint32_t h = *(uint32_t*)(wraps + 0x10 + 4 * cur); uint8_t** table = *(uint8_t***)(e + 0x180);
    if (!h || !Readable(table + (h & 0xffff), 4)) return nullptr;
    uint8_t* skin = table[h & 0xffff];
    if (!Readable(skin, 0x54) || !*(int*)(skin + 0x50)) return nullptr;
    uint8_t** zone = *(uint8_t***)(skin + 0x4c);
    if (!Readable(zone, 4) || !Readable(*zone, 0x48)) return nullptr;
    uint8_t** l = *(uint8_t***)(*zone + 0x3c); int n = *(int*)(*zone + 0x40);
    if (n <= 0 || n > 4096 || !Readable(l, n * 4)) return nullptr;
    uint8_t* best = nullptr; float bd = 30;
    for (int i = 0; i < n; i++) {
        if (!Readable(l[i], 0x68) || !(l[i][0xd] & 0x80)) continue;
        const float* p = (const float*)(l[i] + 0x1c);           // where it shines from
        float d = sqrtf((p[0] - eye[0]) * (p[0] - eye[0]) + (p[1] - eye[1]) * (p[1] - eye[1]) + (p[2] - eye[2]) * (p[2] - eye[2]));
        if (d < bd) { bd = d; best = l[i]; }
    }
    return best;
}

void WorldDone() {                                              // the room is drawn; decide about the next picture
    be::SetSpot(nullptr);
    g_lit = false;
    static bool hid;
    if (!g_on && !hid) return;
    float eye[3]; uint8_t* me = tags::Me(eye);
    uint8_t* r = QolRenderer();
    if (!me || !r || !Readable(r, 0x80) || !Readable(*(void**)(r + 0x7c), 0x5c)) return;
    bool on = me[0x954] == 1 && me[0xdf0] < 3;
    uint8_t* game = GameLight(me, eye);
    if (!g_on) { if (game && on) game[0xc] |= 1; hid = false; return; }     // setting switched off: the game's is back
    if (!on) return;
    if (game) { game[0xc] &= ~1; hid = true; }
    const float* M = (const float*)(*(uint8_t**)(r + 0x7c) + 0x2c);         // world -> camera, scaled along x and z
    float sx = sqrtf(M[0] * M[0] + M[3] * M[3] + M[6] * M[6]), sz = sqrtf(M[2] * M[2] + M[5] * M[5] + M[8] * M[8]), sy = sqrtf(M[1] * M[1] + M[4] * M[4] + M[7] * M[7]);
    float kx = *(float*)(r + 0x4c), ky = *(float*)(r + 0x50);
    if (!(sx > 0.01f && sy > 0.01f && sz > 0.01f && kx > 10 && ky > 10)) return;
    be::Spot& s = g_spot;
    s.cx = *(float*)(r + 0x44); s.cy = *(float*)(r + 0x48); s.px = 1 / (kx * sx); s.py = 1 / (ky * sy); s.pz = 1 / sz;
    s.pos[0] = 4; s.pos[1] = -5; s.pos[2] = 6;                  // beside the barrel
    float to[3] = {-4, 5, 294}, l = sqrtf(to[0] * to[0] + to[1] * to[1] + to[2] * to[2]);
    for (int i = 0; i < 3; i++) s.dir[i] = to[i] / l;
    s.power = 1;
    g_lit = true;
}
void FrameStart() { be::SetSpot(g_lit ? &g_spot : nullptr); if (!HudSeenRecently()) g_lit = false; }

}  // namespace torch
