// Flashlight: the game's own is a soft patch added to the light of the wall ahead. This shines a beam
// instead: the pixel shader lights every solid surface in its cone, from the weapon forwards, using
// the surface's own texture, direction and distance. The game still decides when it is on.
#include "qol.h"
#include <math.h>

namespace torch {

int g_on;
static be::Spot g_spot;
static bool g_lit;

static uint8_t* g_me;                                           // the player's character

// The game places its own lamp here, many times a second, with its colour. Ours is given black while the
// beam is on, so its patch of light is gone; without the beam the next call gives it its colour back.
// (Switching the lamp off after the fact does not work: the game keeps switching it on, and the wall flickers.)
static void __fastcall PlaceLamp(uint8_t* lamp, void*, const float* pos, const float* colour, float range, const float* from) {
    static const float black[3] = {};
    if (g_on && g_me && Readable(g_me + 0x8f8 + 0x78, 8)) {
        uint8_t* first = *(uint8_t**)(g_me + 0x8f8 + 0x78); int n = *(int*)(g_me + 0x8f8 + 0x7c);
        if (n > 0 && n <= 16 && lamp >= first && lamp < first + 20 * n) colour = black;
    }
    typedef void(__thiscall * Fn)(void*, const float*, const float*, float, const float*);
    ((Fn)0x472f70)(lamp, pos, colour, range, from);
}

bool g_ok;
void Init() {
    g_on = IniInt("Flashlight", "RealBeam", 0);
    const uintptr_t at = 0x624502;
    if (!Readable((void*)at, 5) || memcmp((void*)at, "\xe8\x69\xea\xe4\xff", 5)) { Log("flashlight: this swat.exe build is not recognised - original light only"); return; }
    uint8_t call[5] = {0xe8}; int32_t rel = (int32_t)((uintptr_t)&PlaceLamp - (at + 5));
    memcpy(call + 1, &rel, 4);
    g_ok = WriteCode(at, call, 5);
}

void WorldDone() {                                              // the room is drawn; decide about the next picture
    be::SetSpot(nullptr);
    g_lit = false;
    if (!g_on || !g_ok) return;
    float eye[3]; uint8_t* me = tags::Me(eye);
    uint8_t* r = QolRenderer();
    if (!me || !r || !Readable(r, 0x80) || !Readable(*(void**)(r + 0x7c), 0x5c)) return;
    g_me = me;
    if (me[0x954] != 1 || me[0xdf0] >= 3) return;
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
