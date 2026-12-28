// Backend: draws what the DirectDraw / Direct3D 6 front end receives, with Direct3D 11.
// All coordinates the front end passes are in the game's own screen pixels ("virtual" resolution,
// e.g. 800x600 menus or 1920x1080 missions). The backend renders at the output's resolution and
// scales; the game never notices.
#pragma once
#include "common.h"
#include <d3d.h>

namespace be {

struct Tex;                                     // a GPU texture (BGRA8)

bool Init(HWND hwnd);                           // create device / swap chain (once)
bool Ready();
HWND Window();
void Shutdown();

void SetVirtualMode(int w, int h);              // the game's resolution changed
void GetVirtualMode(int* w, int* h);
void GetOutputSize(int* w, int* h);
struct Mapping { double scale, offX, offY; };   // output pixel = off + virtual * scale
Mapping GetMapping();

// textures
Tex* TexCreate(int w, int h, bool mipmaps);
void TexUpload(Tex* t, const uint32_t* argb, int pitchBytes);   // whole texture, 0xAARRGGBB
void TexDestroy(Tex* t);

// Direct3D 6 state
void SetRenderState6(uint32_t state, uint32_t value);
void SetTextureStageState6(uint32_t stage, uint32_t type, uint32_t value);
void SetTexture(uint32_t stage, Tex* t, bool keyed);           // keyed: texture uses its colour key
void SetViewport(int x, int y, int w, int h, float minZ, float maxZ);
struct Spot {                                                 // a beam of light in camera space (x right, y up, z forward)
    float cx, cy, px, py, pz;                                 // pixel + depth -> camera space
    float pos[3], dir[3], power;
};
void SetSpot(const Spot* s);                                  // for solid 3D drawing from now on; nullptr = off
// short lights that shine in every direction (muzzle flashes)
enum { FLASHES = 4, FLASH_MAP = 24 };
struct Flash { float at[3], power; };                         // in the world; 0 = off
struct FlashView { float M[12], cam[3][4], cx, cy, px[3]; };  // the game's matrix; world -> camera; pixel + depth -> camera space
void SetFlashes(const Flash* f, void (*view)(FlashView*));    // for solid 3D drawing from now on; view brings the camera up to date
void SetFlashMap(int i, const float* dist);                   // how far flash i reaches in each direction, FLASH_MAP squared
void Clear(uint32_t count, const D3DRECT* rects, uint32_t flags, uint32_t color, float z, uint32_t stencil);
void BeginScene();
void EndScene();
void DrawPrimitiveTL(uint32_t prim, uint32_t fvf, const void* verts, uint32_t count);
void DrawIndexedPrimitiveTL(uint32_t prim, uint32_t fvf, const void* verts, uint32_t nverts, const uint16_t* idx, uint32_t nidx);

// 2D (DirectDraw blits onto the game's back buffer)
void Blit(Tex* t, int texW, int texH, const RECT& src, const RECT& dst, bool blend);   // blend: alpha from texture
void SetBackdrop(Tex* t, float x, float y, float w, float h, int brightness);   // this frame: picture behind the game's, output pixels
void Fill(const RECT* r, uint32_t argb);                        // nullptr = whole screen
bool ReadBack(const RECT& r, uint32_t* out, int pitchPixels, bool recentOk = false);   // game pixels, 0xAARRGGBB;
                                                                 // recentOk: last frame's picture is fine (no waiting)
void Present();

// overlay drawn over the finished picture at output resolution (QoL features)
void OverlayClear();
void OverlayAdd(Tex* t, int x, int y, int w, int h);
void SetPresentCallback(void (*fn)());
void SetWorldCallback(void (*fn)());                          // called when the 3D world is drawn, before edge smoothing
void SaveState();                                             // the Direct3D 6 state, around drawing of our own
void RestoreState();
void TraceState();

// ambient occlusion (soft shading where surfaces meet), applied between the 3D world and the HUD
void SetProjection(float fx, float fy, float cx, float cy);   // the game's projection, game pixels
void ApplyAO();
void WorldDone();                                             // the 3D world is drawn, the HUD comes next: AO, FXAA, sharpening
void SettingsChanged();                                       // g_cfg changed: applied at the end of this frame
extern bool g_offscreen;                                      // test rig: window beside the monitor
extern uint32_t g_presents;                                               // finished pictures so far
void GrabOutput(void (*fn)(const uint32_t* px, int w, int h));  // test rig: the next finished picture, overlay included
bool MsaaSupported(int samples);
bool AOAvailable();

}  // namespace be
