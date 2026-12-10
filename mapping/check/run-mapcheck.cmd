@echo off
setlocal
rem Builds Peace's map checker, mapping\check\mapcheck.c (which includes
rem navgraph.c and audit.c), against the engine's own collision code and the game's own
rem movement: the same sources as dev\tests\run-snd.cmd's sd_map test,
rem optimised (/O2: the movement graph runs the real Pmove millions of times).
rem Output: out\build\mapcheck\mapcheck.exe
rem Run from an x64 Native Tools Command Prompt for Visual Studio. Any
rem arguments run the checker afterwards, e.g.
rem   mapping\check\run-mapcheck.cmd --gametype all assets\baseq3\maps\peace_sd.bsp
where cl >nul 2>nul
if errorlevel 1 (
  echo run-mapcheck: cl not found - run this from an x64 Native Tools Command Prompt for VS 1>&2
  exit /b 1
)
pushd "%~dp0..\.."
if not exist out\build\mapcheck mkdir out\build\mapcheck
set test_flags=/nologo /TC /W3 /O2 /Gy /D_CRT_SECURE_NO_WARNINGS /Foout\build\mapcheck\
set test_common=code\qcommon\q_math.c code\qcommon\q_shared.c
cl %test_flags% /Feout\build\mapcheck\mapcheck.exe mapping\check\mapcheck.c code\game\bg_loadout.c code\game\bg_misc.c code\game\bg_slidemove.c code\qcommon\cm_load.c code\qcommon\cm_trace.c code\qcommon\cm_test.c code\qcommon\cm_patch.c code\qcommon\cm_polylib.c code\qcommon\md4.c %test_common% /link /OPT:REF
if errorlevel 1 goto fail
popd
if "%~1"=="" exit /b 0
"%~dp0..\..\out\build\mapcheck\mapcheck.exe" %*
exit /b %errorlevel%
:fail
popd
exit /b 1
