@echo off
setlocal
cd /d "%~dp0"
if exist "%USERPROFILE%\.local\mingw64\bin\cmake.exe" set "PATH=%USERPROFILE%\.local\mingw64\bin;%PATH%"
if exist "%USERPROFILE%\.local\ninja\ninja.exe" set "PATH=%USERPROFILE%\.local\ninja;%PATH%"
if exist "%USERPROFILE%\.local\vulkan-sdk\Bin\glslc.exe" set "VULKAN_SDK=%USERPROFILE%\.local\vulkan-sdk"
if defined VULKAN_SDK set "PATH=%VULKAN_SDK%\Bin;%PATH%"

if not exist build-debug\CMakeCache.txt (
    cmake --preset debug
    if errorlevel 1 goto error
)
cmake --build build-debug --parallel 4
if errorlevel 1 goto error
build-debug\vulkan-starter-app.exe
if errorlevel 1 goto error
exit /b 0

:error
pause
exit /b 1
