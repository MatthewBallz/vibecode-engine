@echo off
setlocal
cd /d "%~dp0"
set "preset=%~1"
if "%preset%"=="" set "preset=windows-msvc-release"
set "cfg=Release"
if /i "%preset%"=="windows-msvc-debug" set "cfg=Debug"
cmake --preset "%preset%" || exit /b 1
cmake --build --preset "%preset%" || exit /b 1
ctest --test-dir "build/%preset%" -C %cfg% --output-on-failure || exit /b 1
