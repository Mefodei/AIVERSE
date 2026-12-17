@echo off
rem Double-click launcher for the AIVERSE SPAS-12 Anatomy Dismemberment FPS Demo on Windows.
rem Locates the prebuilt external binary automatically (no hardcoded local paths).
setlocal EnableExtensions
cd /d "%~dp0..\.." || exit /b 1

set "EXE="
if defined BUILD_ROOT (
    if exist "%BUILD_ROOT%\root-msvc\Release\aiverse_demo_anatomy_fps_spas.exe" set "EXE=%BUILD_ROOT%\root-msvc\Release\aiverse_demo_anatomy_fps_spas.exe"
    if not defined EXE if exist "%BUILD_ROOT%\anatomy-damage\root-msvc\Release\aiverse_demo_anatomy_fps_spas.exe" set "EXE=%BUILD_ROOT%\anatomy-damage\root-msvc\Release\aiverse_demo_anatomy_fps_spas.exe"
    if not defined EXE if exist "%BUILD_ROOT%\anatomy-fps\Release\aiverse_demo_anatomy_fps_spas.exe" set "EXE=%BUILD_ROOT%\anatomy-fps\Release\aiverse_demo_anatomy_fps_spas.exe"
)

if not defined EXE (
    for /d %%D in ("..\*") do (
        if not defined EXE if exist "%%~fD\anatomy-damage\root-msvc\Release\aiverse_demo_anatomy_fps_spas.exe" set "EXE=%%~fD\anatomy-damage\root-msvc\Release\aiverse_demo_anatomy_fps_spas.exe"
        if not defined EXE if exist "%%~fD\root-msvc\Release\aiverse_demo_anatomy_fps_spas.exe" set "EXE=%%~fD\root-msvc\Release\aiverse_demo_anatomy_fps_spas.exe"
        if not defined EXE if exist "%%~fD\anatomy-fps\Release\aiverse_demo_anatomy_fps_spas.exe" set "EXE=%%~fD\anatomy-fps\Release\aiverse_demo_anatomy_fps_spas.exe"
    )
)

if not defined EXE (
    echo [anatomy-fps-spas] Binary aiverse_demo_anatomy_fps_spas.exe was not found.
    echo Build it first into your external BUILD_ROOT:
    echo   cmake -S . -B %%BUILD_ROOT%%\anatomy-fps -DAIVERSE_BUILD_ANATOMY_FPS_DEMO=ON
    echo   cmake --build %%BUILD_ROOT%%\anatomy-fps --config Release --target aiverse_demo_anatomy_fps_spas
    pause
    exit /b 1
)

echo [anatomy-fps-spas] Launching interactive 3D SPAS-12 Anatomy FPS Demo...
"%EXE%" %*
set "RC=%ERRORLEVEL%"
if not "%RC%"=="0" (
    echo [anatomy-fps-spas] Exited with code %RC%.
    pause
)
exit /b %RC%
