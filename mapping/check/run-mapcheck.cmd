@echo off
setlocal
rem Builds Peace's map checker, mapping\check\mapcheck.c (which includes
rem navgraph.c and audit.c), against the engine's own collision code and the
rem game's own movement: the sources in mapping\check\sources.txt (the list the
rem game's own CMake build, cmake\mapcheck.cmake, and mapping\tools\peacemap.py
rem compile too, with the same flags), optimised (/O2: the movement graph runs
rem the real Pmove millions of times), with MSVC's static runtime and an 8 MB
rem stack (Linux's default).
rem Output: out\build\mapcheck\mapcheck.exe. The game's build also puts one
rem beside its binaries (out\build\x64-Debug\Debug\mapcheck.exe), and peacemap
rem uses that one first.
rem It finds Visual Studio's compiler itself (vswhere), so it runs from any
rem prompt or by double-click; no Native Tools prompt and no admin rights. Any
rem arguments run the checker afterwards, e.g.
rem   mapping\check\run-mapcheck.cmd --gametype all assets\baseq3\maps\peace_sd.bsp
pushd "%~dp0..\.."
where cl >nul 2>nul
if not errorlevel 1 goto have_cl
rem vswhere comes with every Visual Studio since 2017. It is run from its own
rem folder so that no quoted path goes into FOR /F's command.
set "vsinstaller=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer"
if not exist "%vsinstaller%\vswhere.exe" goto no_vs
set "vsdir="
pushd "%vsinstaller%"
for /f "usebackq tokens=*" %%i in (`.\vswhere.exe -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "vsdir=%%i"
popd
if not defined vsdir goto no_vs
if not exist "%vsdir%\VC\Auxiliary\Build\vcvars64.bat" goto no_vs
call "%vsdir%\VC\Auxiliary\Build\vcvars64.bat" >nul
cd /d "%~dp0..\.."
where cl >nul 2>nul
if errorlevel 1 goto no_vs
:have_cl
if not exist out\build\mapcheck mkdir out\build\mapcheck
setlocal EnableDelayedExpansion
set "sources="
for /f "usebackq eol=# tokens=* delims=" %%f in ("mapping\check\sources.txt") do set "sources=!sources! %%f"
cl /nologo /TC /W3 /wd4267 /O2 /Gy /MT /MP /D_CRT_SECURE_NO_WARNINGS /Foout\build\mapcheck\ /Feout\build\mapcheck\mapcheck.exe !sources! /link /OPT:REF /STACK:8388608
if errorlevel 1 goto fail
endlocal
popd
if "%~1"=="" exit /b 0
"%~dp0..\..\out\build\mapcheck\mapcheck.exe" %*
exit /b %errorlevel%
:no_vs
echo run-mapcheck: the map checker needs Visual Studio's C++ compiler: install Visual Studio 2022 Community (free; a newer Visual Studio works too) or its Build Tools, with "Desktop development with C++" ticked, then try again 1>&2
popd
exit /b 1
:fail
popd
exit /b 1
