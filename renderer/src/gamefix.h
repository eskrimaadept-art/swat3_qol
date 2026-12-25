#pragma once
#include "common.h"
void GameFixEarly();     // at DLL load: intro skip
void GameFixInstall();   // at the first DirectDrawCreate: everything else
void GameFixDrawDistance();  // the draw distance setting changed
extern float g_rawVfov;                      // vertical field of view the game asked for (radians); below 60 degrees = zoomed
