@echo off
rem Builds both executables with MSVC (cl.exe / rc.exe).
rem Run from a "x64 Native Tools Command Prompt", or just double-click this file:
rem the script tries to locate Visual Studio via vswhere first.
setlocal
cd /d "%~dp0"

where cl.exe >nul 2>nul
if errorlevel 1 goto find_vs
where rc.exe >nul 2>nul
if not errorlevel 1 goto have_cl

:find_vs
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto no_cl
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR goto no_cl
if not exist "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" goto no_cl
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul
where cl.exe >nul 2>nul
if errorlevel 1 goto no_cl
goto have_cl

:no_cl
echo [error] cl.exe not found.
echo         Install Visual Studio "Desktop development with C++",
echo         or build with MinGW-w64:  make
exit /b 1

:have_cl
if not exist build mkdir build

rc /nologo /fo build\app.res /I res /I . res\app.rc
if errorlevel 1 exit /b 1

set COMMON=src\util.c src\json.c src\http.c src\tools.c src\config.c src\agent.c
set CFLAGS=/nologo /O2 /W3 /utf-8 /D_CRT_SECURE_NO_WARNINGS /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /Isrc
set LIBS=user32.lib gdi32.lib shell32.lib ole32.lib comctl32.lib winhttp.lib advapi32.lib uxtheme.lib

cl %CFLAGS% %COMMON% src\ui.c src\main_gui.c build\app.res ^
  /link /SUBSYSTEM:WINDOWS /ENTRY:wWinMainCRTStartup /OUT:simple-agent.exe %LIBS%
if errorlevel 1 exit /b 1

cl %CFLAGS% %COMMON% src\cli.c src\selftest.c src\main_cli.c ^
  /link /SUBSYSTEM:CONSOLE /OUT:simple-agent-cli.exe %LIBS%
if errorlevel 1 exit /b 1

del /q *.obj 2>nul
echo.
echo built: simple-agent.exe  simple-agent-cli.exe
echo test : simple-agent-cli.exe --selftest
