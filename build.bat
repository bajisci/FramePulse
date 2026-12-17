@echo off
setlocal

set "VCVARS=C:\Program Files (x86)\Microsoft Visual Studio\2019\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
if not exist "%VCVARS%" (
    set "VCVARS=C:\Program Files (x86)\Microsoft Visual Studio\2019\Community\VC\Auxiliary\Build\vcvars64.bat"
)
if not exist "%VCVARS%" (
    echo [ERROR] Could not find Visual Studio vcvars64.bat
    exit /b 1
)

call "%VCVARS%" >nul 2>&1
if errorlevel 1 (
    echo [ERROR] Failed to initialize MSVC environment
    exit /b 1
)

if not exist "bin" mkdir "bin"
if not exist "obj" mkdir "obj"

echo Compiling FramePulse resources...
rc.exe /nologo /fo obj\framepulse.res src\framepulse.rc
if errorlevel 1 (
    echo [ERROR] Resource compilation failed!
    exit /b 1
)

echo Compiling FramePulse (x64 Release)...
cl.exe /nologo /utf-8 /O2 /GL /MT /EHsc /std:c++17 /W4 /DUNICODE /D_UNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN ^
    /Foobj\ ^
    src\main.cpp ^
    src\config.cpp ^
    src\fps_monitor.cpp ^
    src\sys_monitor.cpp ^
    src\overlay_window.cpp ^
    src\settings_window.cpp ^
    obj\framepulse.res ^
    /Fe:bin\FramePulse.exe ^
    /link /LTCG /SUBSYSTEM:WINDOWS /MANIFEST:EMBED /MANIFESTINPUT:src\framepulse.manifest ^
    user32.lib gdi32.lib advapi32.lib shell32.lib ole32.lib comctl32.lib ^
    d2d1.lib dwrite.lib dxgi.lib pdh.lib powrprof.lib psapi.lib

if errorlevel 1 (
    echo [ERROR] Build failed!
    exit /b 1
)

echo.
echo [SUCCESS] Built bin\FramePulse.exe
for %%A in (bin\FramePulse.exe) do echo Size: %%~zA bytes
endlocal
