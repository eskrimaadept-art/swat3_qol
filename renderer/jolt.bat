@echo off
rem Builds build\jolt\jolt.lib (physics for the ragdolls) once; build.bat calls this when it is missing.
setlocal
set VS=C:\Program Files\Microsoft Visual Studio\2022\Community
call "%VS%\VC\Auxiliary\Build\vcvars32.bat" >nul 2>nul
cd /d "%~dp0"
if not exist build\jolt mkdir build\jolt
(for /r third_party\JoltPhysics\Jolt %%f in (*.cpp) do @echo "%%f") > build\jolt\files.rsp
cl /nologo /std:c++17 /O2 /MT /EHs-c- /GR- /GS- /Zc:threadSafeInit- /utf-8 /MP6 /w /DNDEBUG /Ithird_party\JoltPhysics /Fobuild\jolt\ /c @build\jolt\files.rsp || exit /b 1
lib /nologo /out:build\jolt\jolt.lib build\jolt\*.obj || exit /b 1
del build\jolt\*.obj
echo built build\jolt\jolt.lib
