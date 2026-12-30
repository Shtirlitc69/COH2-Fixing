@echo off
setlocal EnableExtensions
pushd "%~dp0"

echo [COH2-Fixing] Locating Visual Studio x64 build tools...
set "VCVARS="

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if exist "%VSWHERE%" (
    for /f "usebackq delims=" %%I in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do (
        if exist "%%I\VC\Auxiliary\Build\vcvars64.bat" set "VCVARS=%%I\VC\Auxiliary\Build\vcvars64.bat"
    )
)

if not defined VCVARS (
    for %%P in (
        "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
        "C:\Program Files\Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvars64.bat"
        "C:\Program Files\Microsoft Visual Studio\2022\Enterprise\VC\Auxiliary\Build\vcvars64.bat"
        "C:\Program Files\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
        "C:\Program Files (x86)\Microsoft Visual Studio\2019\Community\VC\Auxiliary\Build\vcvars64.bat"
        "C:\Program Files (x86)\Microsoft Visual Studio\2019\Professional\VC\Auxiliary\Build\vcvars64.bat"
        "C:\Program Files (x86)\Microsoft Visual Studio\2019\Enterprise\VC\Auxiliary\Build\vcvars64.bat"
        "C:\Program Files (x86)\Microsoft Visual Studio\2019\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
    ) do (
        if not defined VCVARS if exist "%%~P" set "VCVARS=%%~P"
    )
)

if not defined VCVARS (
    echo [ERROR] Could not find vcvars64.bat. Install Visual Studio 2019/2022 with C++ x64 tools.
    popd
    exit /b 1
)

echo [COH2-Fixing] Using "%VCVARS%"
call "%VCVARS%" >nul
if errorlevel 1 (
    echo [ERROR] Failed to initialize MSVC x64 environment.
    popd
    exit /b 1
)

if not exist "build" mkdir "build"

echo [COH2-Fixing] Assembling version_proxy.asm...
ml64 /nologo /c /Fo"build\version_proxy_asm.obj" "src\version_proxy.asm"
if errorlevel 1 goto :fail

echo [COH2-Fixing] Compiling C++ sources...
cl /nologo /O2 /MT /W4 /EHsc /DUNICODE /D_UNICODE /DNDEBUG /c ^
    /Fo"build\\" ^
    "src\version_proxy.cpp" ^
    "src\config.cpp" ^
    "src\logger.cpp" ^
    "src\iat_hook.cpp" ^
    "src\pattern_scan.cpp" ^
    "src\patches.cpp" ^
    "src\dllmain.cpp"
if errorlevel 1 goto :fail

echo [COH2-Fixing] Linking build\version.dll...
link /nologo /DLL /OUT:"build\version.dll" /DEF:"src\version.def" ^
    /MACHINE:X64 /OPT:REF /OPT:ICF ^
    "build\version_proxy_asm.obj" ^
    "build\version_proxy.obj" ^
    "build\config.obj" ^
    "build\logger.obj" ^
    "build\iat_hook.obj" ^
    "build\pattern_scan.obj" ^
    "build\patches.obj" ^
    "build\dllmain.obj" ^
    user32.lib winmm.lib kernel32.lib
if errorlevel 1 goto :fail

copy /Y "config\coh2_fixing.ini" "build\coh2_fixing.ini" >nul
if errorlevel 1 goto :fail

echo [COH2-Fixing] Build succeeded:
dir /B "build\version.dll" "build\coh2_fixing.ini"
popd
exit /b 0

:fail
echo [ERROR] Build failed.
popd
exit /b 1
