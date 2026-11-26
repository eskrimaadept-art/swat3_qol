// SWAT 3 ragdoll (dsound.dll): shared declarations.
#pragma once
#ifdef RAG_HARNESS
#include "../tests/shim.h"         // stand-in for Windows, for the offline physics test
#else
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#endif

#define RAGDOLL_VERSION "0.6.3"

struct RagConfig {
    int enabled = 1;
    float delay = 0.3f;          // seconds of death animation before physics
    float gravity = 1.0f;
    float friction = 0.6f;
    int includeDowned = 0;
    float bulletPush = 1.0f;
    int alreadyLying = 0;
    float stumble = 1.0f;        // dying stumble: how long the body fights to stay up (x 1.2 s), 0 = off
};
extern RagConfig g_rc;
extern char g_dir[MAX_PATH];

void Log(const char* fmt, ...);
static inline bool Readable(const void* p, size_t n) { return p && !IsBadReadPtr(p, n); }
uintptr_t TestAddr(const char* env, uintptr_t def);

// game routines (addresses checked at start-up)
extern uintptr_t g_fnIsClass, g_fnFk, g_fnTrace;

// called from the hooks
extern "C" void __cdecl RagOnSkin(uint8_t* skin);
extern "C" void __cdecl RagOnHit(const float* bullet, const uint32_t* args);
