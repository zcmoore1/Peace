@echo off
rem Peace's map tool. Double-click it for the tool's window, or run it with a
rem command, for example:  peace.cmd new my_map   (peace.cmd help lists them).
rem It finds Python by itself and never needs a special command prompt.
setlocal EnableExtensions DisableDelayedExpansion
set "PEACE_TOOLS=%~dp0tools"
set "PY="
set "PYW="
set "CAND="

rem 1. The Python launcher that python.org's installer puts in Windows
where py >nul 2>nul
if errorlevel 1 goto try_path
py -3 -c "import sys; sys.exit(0 if sys.version_info >= (3, 9) else 1)" >nul 2>nul
if errorlevel 1 goto try_path
set "PY=py -3"
where pyw >nul 2>nul
if not errorlevel 1 set "PYW=pyw -3"
goto found

:try_path
rem 2. python.exe on PATH. Windows' own stand-in for it only says "Python was
rem not found" when it is given anything to run, so it is tried like any other.
for %%P in (python.exe) do set "CAND=%%~$PATH:P"
if defined CAND call :try "%CAND%"
if defined PY goto found

rem 3. Where python.org's installer puts it, for one user or for everyone
for /d %%D in ("%LOCALAPPDATA%\Programs\Python\Python3*") do call :try "%%~D\python.exe"
if defined PY goto found
for /d %%D in ("%ProgramFiles%\Python3*") do call :try "%%~D\python.exe"
if defined PY goto found
goto nopython

:try
if defined PY exit /b 0
if not exist "%~1" exit /b 0
"%~1" -c "import sys; sys.exit(0 if sys.version_info >= (3, 9) else 1)" >nul 2>nul
if errorlevel 1 exit /b 0
set PY="%~1"
if exist "%~dp1pythonw.exe" set PYW="%~dp1pythonw.exe"
exit /b 0

:found
if "%~1"=="" goto window
%PY% "%PEACE_TOOLS%\peacemap.py" %*
exit /b %errorlevel%

:window
rem Double-clicked: the window, without a console window behind it. Until the
rem window is there, or without Tk (which it needs), what the tool needs, in
rem this console, which stays open to be read.
if not exist "%PEACE_TOOLS%\peacemap_window.py" goto console
if not defined PYW goto console
%PY% -c "import tkinter" >nul 2>nul
if errorlevel 1 goto console
start "" %PYW% "%PEACE_TOOLS%\peacemap.py" window
exit /b 0

:console
%PY% "%PEACE_TOOLS%\peacemap.py" window
echo.
pause
exit /b 0

:nopython
echo.
echo   Peace's map tool needs Python 3.9 or newer, and this PC does not have it yet.
echo.
echo   1. On Python's download page press the yellow "Download Python" button.
echo   2. Run what it downloads, tick "Add python.exe to PATH" at the bottom of its
echo      first page, and press "Install Now". No administrator rights are needed.
echo   3. Double-click this file again.
echo.
echo   (Typing python in a command prompt opens the Microsoft Store instead. Do not
echo   use that: this file finds the Python from python.org by itself.)
echo.
echo   Press any key to open Python's download page, or close this window.
pause >nul
start "" "https://www.python.org/downloads/windows/"
exit /b 2
