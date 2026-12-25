#pragma once
#include "common.h"
HRESULT FrontCreateDirectDraw(GUID* guid, void** out);
bool FrontUseTexture(void* direct3DTexture2);            // draw with this texture of the game (stage 0)
uint32_t SurfacePixel(void* surface, int x, int y);     // as ARGB
