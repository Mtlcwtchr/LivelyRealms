@echo off
rem LR-371: build_player.bat - the player's build in one command: pull main and build lr_game_2d.
rem Run it in the player's working copy (LivelyRealms-main); every path is taken from where this script
rem lies, nothing absolute. Replaces the local update_and_build_main.bat (it pointed at D:\AlteraGame).
rem
rem   tools\build_player.bat            close the game, git pull --ff-only, build lr_game_2d
rem   tools\build_player.bat nopull     build only (no pull)
rem
rem The cmake dependencies are fetched once into ..\_deps next to this working copy (shared by all
rem copies of the repo, kept across a fresh build tree). Log: cmake-build-windows\build_player.log.
setlocal enabledelayedexpansion
cd /d "%~dp0.."
set "ROOT=%CD%"
for %%P in ("%ROOT%\..") do set "DEPS=%%~fP\_deps"
set "BUILD=%ROOT%\cmake-build-windows"
set "LOG=%BUILD%\build_player.log"

rem --- the game's exe and DLLs are locked while it runs: close this tree's copy only (a game run
rem from another copy stays)
powershell -NoProfile -Command "$p = Get-Process lr_game_2d -ErrorAction SilentlyContinue | Where-Object { $_.Path -eq '%BUILD%\lr_game_2d.exe' }; if ($p) { Write-Output 'closing lr_game_2d.exe'; $p | Stop-Process -Force; Start-Sleep -Seconds 2 }"

if /i not "%~1"=="nopull" (
    git -C "%ROOT%" pull --ff-only origin main
    if errorlevel 1 (echo PULL FAILED: local changes or a diverged branch, nothing was built & exit /b 1)
)

rem --- toolchain: MSVC env for clang-cl, CLion's bundled cmake/ninja when none on PATH
if not defined VCToolsInstallDir (
    set "VSDEV="
    for %%E in (Community Professional Enterprise BuildTools) do (
        if not defined VSDEV if exist "C:\Program Files\Microsoft Visual Studio\2022\%%E\Common7\Tools\VsDevCmd.bat" set "VSDEV=C:\Program Files\Microsoft Visual Studio\2022\%%E\Common7\Tools\VsDevCmd.bat"
    )
    if not defined VSDEV (echo build_player: VsDevCmd.bat not found & exit /b 2)
    call "!VSDEV!" -arch=x64 -host_arch=x64 >nul 2>&1
)
where cmake >nul 2>&1
if errorlevel 1 (
    for /d %%D in ("C:\Program Files\JetBrains\CLion*") do (
        if exist "%%D\bin\cmake\win\x64\bin\cmake.exe" set "PATH=%%D\bin\cmake\win\x64\bin;%%D\bin\ninja\win\x64;!PATH!"
    )
)
where cmake >nul 2>&1
if errorlevel 1 (echo build_player: cmake not found & exit /b 2)

rem --- configure once: the user's preset "windows" when there is one, else the player's settings by
rem hand (no tests, no editor, no scene-model preparation: only what lr_game_2d needs)
if not exist "%BUILD%\CMakeCache.txt" (
    if not exist "%BUILD%" mkdir "%BUILD%"
    echo configuring %BUILD% ^(dependencies in %DEPS%^)
    if exist "%ROOT%\CMakeUserPresets.json" (
        cmake --preset windows -DFETCHCONTENT_BASE_DIR="%DEPS%" > "%LOG%" 2>&1
    ) else (
        cmake -S "%ROOT%" -B "%BUILD%" -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_C_COMPILER=clang-cl -DCMAKE_CXX_COMPILER=clang-cl -DASR_BUILD_TESTS=OFF -DASR_BUILD_ENGINE_EDITOR=OFF -DASR_PREPARE_SCENE_MODELS=OFF -DFETCHCONTENT_BASE_DIR="%DEPS%" > "%LOG%" 2>&1
    )
    if errorlevel 1 goto failed
)

echo building lr_game_2d ...
set "T0=%time%"
cmake --build "%BUILD%" --target lr_game_2d >> "%LOG%" 2>&1
if errorlevel 1 goto failed
echo BUILD OK  (%T0% - %time%)
echo exe: %BUILD%\lr_game_2d.exe    ASCII client: http://127.0.0.1:8766/ascii
exit /b 0

:failed
echo BUILD FAILED, full log: %LOG%
powershell -NoProfile -Command "Get-Content '%LOG%' | Select-String -Pattern 'error' | Select-Object -First 20 | ForEach-Object { $_.Line }"
exit /b 1
