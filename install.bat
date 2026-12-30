@echo off
setlocal EnableExtensions
pushd "%~dp0"

set "TARGET=%~1"
if not defined TARGET set "TARGET=d:\SteamLibrary\steamapps\common\Company of Heroes 2"

if not exist "build\version.dll" (
    echo [ERROR] build\version.dll not found. Run build.bat first.
    popd
    exit /b 1
)

if not exist "%TARGET%\RelicCoH2.exe" (
    echo [ERROR] RelicCoH2.exe not found in "%TARGET%".
    echo Usage: install.bat "C:\Path\To\Company of Heroes 2"
    popd
    exit /b 1
)

copy /Y "build\version.dll" "%TARGET%\version.dll" >nul
if errorlevel 1 (
    echo [ERROR] Failed to copy version.dll. Make sure the game is closed.
    popd
    exit /b 1
)

if not exist "%TARGET%\coh2_fixing.ini" (
    copy /Y "build\coh2_fixing.ini" "%TARGET%\coh2_fixing.ini" >nul
) else (
    echo [COH2-Fixing] Keeping existing coh2_fixing.ini in "%TARGET%".
)

echo [COH2-Fixing] Installed to "%TARGET%".
echo [COH2-Fixing] To uninstall, simply delete version.dll, coh2_fixing.ini, and coh2_fixing.log from that folder.
popd
exit /b 0
