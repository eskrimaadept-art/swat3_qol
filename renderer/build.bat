@echo off
rem Builds build\msvc\ddraw.dll (32-bit) with Visual Studio 2022. build.sh does the same with clang on Linux.
setlocal
set VS=C:\Program Files\Microsoft Visual Studio\2022\Community
call "%VS%\VC\Auxiliary\Build\vcvars32.bat" >nul 2>nul
cd /d "%~dp0"
if not exist build\msvc mkdir build\msvc
if not exist build\jolt\jolt.lib call jolt.bat || exit /b 1
cl /nologo /std:c++17 /O2 /MT /EHs-c- /GR- /GS- /Zc:threadSafeInit- /utf-8 /MP /W3 /wd4996 /wd4244 /wd4267 /wd4305 /D_CRT_SECURE_NO_WARNINGS /DNDEBUG /Ithird_party\JoltPhysics /Fobuild\msvc\ /c src\*.cpp || exit /b 1
link /nologo /dll /machine:x86 /out:build\msvc\ddraw.dll /def:src\ddraw_msvc.def /implib:build\msvc\ddraw_imp.lib build\msvc\*.obj build\jolt\jolt.lib kernel32.lib user32.lib gdi32.lib ole32.lib uuid.lib dxguid.lib || exit /b 1
echo built build\msvc\ddraw.dll
