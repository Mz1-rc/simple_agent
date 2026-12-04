@echo off
rem Builds (if needed) and starts the GUI.
setlocal
cd /d "%~dp0"

if not exist simple-agent.exe (
  where gcc.exe >nul 2>nul
  if errorlevel 1 (
    echo no simple-agent.exe yet.
    echo   MinGW:  make
    echo   MSVC :  build.bat
    pause
    exit /b 1
  )
  where mingw32-make.exe >nul 2>nul
  if errorlevel 1 (
    make
  ) else (
    mingw32-make
  )
  if errorlevel 1 (
    pause
    exit /b 1
  )
)

start "" simple-agent.exe %*
