@echo off
setlocal EnableExtensions DisableDelayedExpansion
cd /d "%~dp0" || exit /b 1
set "mode=release"
set "target=editor"
set "force=0"
:args
if "%~1"=="" goto build
if /i "%~1"=="--help" goto help
if /i "%~1"=="rebuild" (set "force=1"& goto next)
for %%m in (debug release) do (
    if /i "%~1"=="%%m" (set "mode=%%m"& goto next)
    if /i "%~1"=="windows-msvc-%%m" (set "mode=%%m"& goto next)
)
for %%t in (editor run test gpu) do if /i "%~1"=="%%t" (set "target=%%t"& goto next)
echo Invalid option "%~1"
exit /b 2
:next
shift
goto args
:help
echo Usage: build.bat [editor^|run^|test^|gpu] [debug^|release] [rebuild]
exit /b 0

:build
where cl.exe >nul 2>nul || (echo Use the x64 Developer Command Prompt& exit /b 1)
if not defined SDL3_DIR (echo Set SDL3_DIR& exit /b 1)
if not defined GLM_DIR (echo Set GLM_DIR& exit /b 1)
if not defined VULKAN_SDK (echo Set VULKAN_SDK& exit /b 1)
set "ui=third_party\imgui"
set "out=build\windows-msvc-%mode%"
set "obj=%out%\objects"
set "bin=%out%\%mode%"
for %%d in (%obj% %bin% %out%\shaders) do if not exist %%d mkdir %%d || exit /b 1
set "root=%CD:\=/%"
set "flags=/nologo /std:c++20 /utf-8 /bigobj /DNOMINMAX /DWIN32_LEAN_AND_MEAN"
set "flags=%flags% /Iapp /Isrc /Ithird_party\cgltf /Ithird_party\miniaudio /I%ui% /I%ui%\backends /Ithird_party\stb /Ithird_party\vulkan-headers\include"
set flags=%flags% /I"%SDL3_DIR%\include" /I"%GLM_DIR%"
set flags=%flags% /D"VKENGINE_ASSET_DIR=\"%root%/assets\"" /D"VKENGINE_SHADER_DIR=\"%root%/%out:\=/%/shaders\""
set flags=%flags% /D"VKENGINE_BLEND_SCRIPT=\"%root%/tools/import_blend.py\""
set "ld=/NOLOGO /INCREMENTAL:NO"
if "%mode%"=="debug" (
    set "opt=/Od /Z7 /MDd"
    set "ld=%ld% /DEBUG"
) else (
    set "opt=/O2 /DNDEBUG /MD"
)
set "cc=cl /MP%JOBS% /c /Fo%obj%\ %opt%"
set libs="%SDL3_DIR%\lib\x64\SDL3.lib" "%VULKAN_SDK%\Lib\vulkan-1.lib"
set "shader=glslangValidator -V"
where glslangValidator >nul 2>nul || set "shader=glslc"
for %%s in (mesh.vert mesh.frag) do %shader% shaders\%%s -o %out%\shaders\%%s.spv || exit /b 1

rem Invalidate cached libraries when the vendored snapshot changes.
if "%force%"=="0" if exist %obj%\external.lib if exist %obj%\SHA256SUMS (
    fc /b third_party\SHA256SUMS %obj%\SHA256SUMS >nul && goto editor
)
%cc% %flags% /w src\Libraries.cpp src\Miniaudio.cpp %ui%\imgui.cpp %ui%\imgui_draw.cpp %ui%\imgui_tables.cpp %ui%\imgui_widgets.cpp %ui%\misc\cpp\imgui_stdlib.cpp %ui%\backends\imgui_impl_sdl3.cpp %ui%\backends\imgui_impl_vulkan.cpp || exit /b 1
lib /NOLOGO /OUT:%obj%\external.lib %obj%\Libraries.obj %obj%\Miniaudio.obj %obj%\imgui*.obj || exit /b 1
copy /Y third_party\SHA256SUMS %obj%\SHA256SUMS >nul || exit /b 1

:editor
%cc% %flags% /W4 src\RendererUnity.cpp src\SceneUnity.cpp app\EditorUnity.cpp app\EditorUI.cpp app\ApplicationUnity.cpp || exit /b 1
link %ld% /OUT:%bin%\vkengine_demo.exe %obj%\RendererUnity.obj %obj%\SceneUnity.obj %obj%\EditorUnity.obj %obj%\EditorUI.obj %obj%\ApplicationUnity.obj %obj%\external.lib %libs% || exit /b 1
copy /Y "%SDL3_DIR%\lib\x64\SDL3.dll" "%bin%\" >nul || exit /b 1
if "%target%"=="editor" exit /b 0
if "%target%"=="run" goto run
%cc% %flags% /W4 tests\WorldTests.cpp tests\SceneTests.cpp tests\AudioTests.cpp tests\ImportTests.cpp app\GalleryIO.cpp app\Import.cpp || exit /b 1
link %ld% /OUT:%bin%\world_tests.exe %obj%\WorldTests.obj || exit /b 1
link %ld% /OUT:%bin%\audio_tests.exe %obj%\AudioTests.obj %obj%\external.lib || exit /b 1
link %ld% /OUT:%bin%\scene_tests.exe %obj%\SceneTests.obj %obj%\SceneUnity.obj %obj%\GalleryIO.obj %obj%\external.lib %libs% || exit /b 1
link %ld% /OUT:%bin%\import_tests.exe %obj%\ImportTests.obj %obj%\SceneUnity.obj %obj%\Import.obj %obj%\external.lib %libs% || exit /b 1
python tools\checks.py "%bin%" "%target%"
exit /b %errorlevel%
:run
"%bin%\vkengine_demo.exe"
exit /b %errorlevel%
