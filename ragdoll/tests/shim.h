// Stand-in for windows.h and the C library, so the ragdoll code can run offline as a 32-bit
// Linux program (tests/harness.cpp). Only what rag.cpp uses.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>
typedef uint32_t DWORD;
typedef int BOOL;
typedef void* HINSTANCE;
typedef void* LPVOID;
typedef union { struct { uint32_t LowPart; int32_t HighPart; } u; long long QuadPart; } LARGE_INTEGER;
#define MAX_PATH 260
#define WINAPI __attribute__((stdcall))
#define __thiscall __attribute__((thiscall))
#define __cdecl __attribute__((cdecl))
#define TRUE 1
extern "C" {
int IsBadReadPtr(const void* p, size_t n);
DWORD GetTickCount();
BOOL QueryPerformanceCounter(LARGE_INTEGER* c);
BOOL QueryPerformanceFrequency(LARGE_INTEGER* f);
void* memcpy(void* d, const void* s, size_t n);
void* memmove(void* d, const void* s, size_t n);
void* memset(void* d, int c, size_t n);
int memcmp(const void* a, const void* b, size_t n);
size_t strlen(const char* s);
int _stricmp(const char* a, const char* b);
void* calloc(size_t n, size_t s);
void* malloc(size_t n);
void free(void* p);
double sin(double), cos(double), acos(double), atan2(double, double), pow(double, double), ceil(double), floor(double);
}
