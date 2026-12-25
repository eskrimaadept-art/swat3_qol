#pragma once
#include "common.h"
HRESULT FrontCreateDirectDraw(GUID* guid, void** out);
uint32_t SurfacePixel(void* surface, int x, int y);     // as ARGB
