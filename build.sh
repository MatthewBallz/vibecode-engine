#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"

compiler=clang
mode=release
target=editor
force=0
usage='Usage: ./build.sh [editor|run|test|gpu] [debug|release] [clang|gcc] [rebuild]'
for arg in "$@"; do
  case $arg in
    clang|gcc) compiler=$arg ;;
    debug|release) mode=$arg ;;
    linux-clang-debug|linux-clang-release|linux-gcc-debug|linux-gcc-release) mode=${arg##*-}; compiler=${arg#linux-}; compiler=${compiler%-*} ;;
    editor|run|test|gpu) target=$arg ;;
    rebuild) force=1 ;;
    -h|--help) echo "$usage"; exit 0 ;;
    *) echo "$usage" >&2; exit 2 ;;
  esac
done
jobs=${JOBS:-$(nproc)}
[[ $jobs =~ ^[1-9][0-9]*$ ]] || { echo 'JOBS must be positive' >&2; exit 2; }
out=build/linux-$compiler-$mode
obj=$out/objects
ui=.deps/imgui-1.92.5
[[ -f $ui/imgui.cpp && -f .deps/miniaudio.h && -f .deps/cgltf.h ]] ||
  { echo 'Run python3 tools/deps.py first' >&2; exit 1; }
mkdir -p "$obj" "$out/shaders"

cxx=clang++
link=()
if [[ $compiler == gcc ]]; then cxx=g++
elif command -v ld.lld >/dev/null; then link+=(-fuse-ld=lld); fi
command -v "$cxx" >/dev/null || { echo "Missing $cxx" >&2; exit 1; }
pkg-config --exists sdl3 || { echo 'Missing SDL3 development files' >&2; exit 1; }
read -ra sdl_cflags <<<"$(pkg-config --cflags sdl3)"
read -ra sdl_libs <<<"$(pkg-config --libs sdl3)"
flags=(-std=c++20 -pthread -Iapp -Isrc -I.deps -I"$ui" -I"$ui/backends" -Ithird_party/stb
       -Ithird_party/vulkan-headers/include "${sdl_cflags[@]}"
       "-DVKENGINE_SHADER_DIR=\"$PWD/$out/shaders\"" "-DVKENGINE_ASSET_DIR=\"$PWD/assets\""
       "-DVKENGINE_BLEND_SCRIPT=\"$PWD/tools/import_blend.py\"")
if [[ $mode == debug ]]; then flags+=(-O0 -g); else flags+=(-O3 -DNDEBUG); fi
libs=("${sdl_libs[@]}" -lvulkan -pthread -ldl)
external=(src/Miniaudio.cpp src/Libraries.cpp "$ui"/{imgui,imgui_draw,imgui_widgets,imgui_tables}.cpp
          "$ui"/misc/cpp/imgui_stdlib.cpp "$ui"/backends/imgui_impl_{sdl3,vulkan}.cpp)
editor=(src/RendererUnity.cpp src/SceneUnity.cpp app/EditorUnity.cpp app/EditorUI.cpp app/ApplicationUnity.cpp)
tests=(tests/{World,Scene,Audio,Import}Tests.cpp app/GalleryIO.cpp app/Import.cpp)

stamp=$obj/config
config=$(printf '%q ' "$(command -v "$cxx")" "${flags[@]}" "${link[@]}" "${libs[@]}")
if ((force)) || [[ ! -f $stamp || build.sh -nt $stamp || $(<"$stamp") != "$config" ]]; then
  printf '%s\n' "$config" > "$stamp"
fi
# clangd opens individual files, including the ones compiled through unity roots.
if [[ ! -f $out/compile_commands.json || $stamp -nt $out/compile_commands.json ||
      app -nt $out/compile_commands.json || src -nt $out/compile_commands.json ||
      tests -nt $out/compile_commands.json ]]; then
  {
    printf '[\n'
    args=
    for arg in "$cxx" "${flags[@]}" -c; do
      arg=${arg//\\/\\\\}
      args+="\"${arg//\"/\\\"}\","
    done
    root=${PWD//\\/\\\\}
    sep=
    for src in app/*.cpp src/*.cpp tests/*.cpp; do
      printf '%s{"directory":"%s","file":"%s","arguments":[%s"%s"]}' \
        "$sep" "${root//\"/\\\"}" "$src" "$args" "$src"
      sep=$',\n'
    done
    printf '\n]\n'
  } > "$out/compile_commands.json"
fi

# Bash read joins the continued lines of compiler depfiles and unescapes spaces.
needs_compile() {
  local dep deps
  [[ -f $1.o && -s $1.d && $1.o -nt $stamp ]] || return 0
  read -a deps < "$1.d" || return 0
  for dep in "${deps[@]:1}"; do
    [[ -f $dep && $1.o -nt $dep ]] || return 0
  done
  return 1
}

# Keep the old object on a failed compile. Never link while a worker is running.
running=0
trap 'wait' EXIT
compile() {
  local src=$1 name=${1##*/} warnings=(-Wall -Wextra -Wno-missing-field-initializers)
  local base=$obj/${name%.cpp}
  needs_compile "$base" || return 0
  if [[ $2 == external ]]; then warnings=(-w); fi
  echo "CXX $src"
  ( "$cxx" "${flags[@]}" "${warnings[@]}" -MMD -MF "$base.tmp.d" -c "$src" -o "$base.tmp.o" &&
    mv "$base.tmp.d" "$base.d" && mv "$base.tmp.o" "$base.o" ) &
  running=$((running + 1))
  if ((running >= jobs)); then wait -n; running=$((running - 1)); fi
}
for src in "${external[@]}"; do compile "$src" external; done
for src in "${editor[@]}"; do compile "$src" project; done
if [[ $target == test || $target == gpu ]]; then
  for src in "${tests[@]}"; do compile "$src" project; done
fi
shader=(glslangValidator -V)
if ! command -v glslangValidator >/dev/null; then shader=(glslc); fi
for name in mesh.vert mesh.frag; do
  spv=$out/shaders/$name.spv
  if [[ ! -f $spv || shaders/$name -nt $spv || $stamp -nt $spv ]]; then
    "${shader[@]}" "shaders/$name" -o "$spv.tmp"
    mv "$spv.tmp" "$spv"
  fi
done
while ((running)); do wait -n; running=$((running - 1)); done

link_program() {
  local exe=$out/$1 src name objects=() dirty=0
  shift
  for src in "$@"; do
    name=${src##*/}
    objects+=("$obj/${name%.cpp}.o")
    if [[ $obj/${name%.cpp}.o -nt $exe ]]; then dirty=1; fi
  done
  if ((dirty)); then
    echo "LINK $exe"
    "$cxx" "${link[@]}" "${objects[@]}" "${libs[@]}" -o "$exe.tmp"
    mv "$exe.tmp" "$exe"
  fi
}
link_program vkengine_demo "${editor[@]}" "${external[@]}"
case $target in
  run) exec "$out/vkengine_demo" ;;
  test|gpu)
    link_program world_tests tests/WorldTests.cpp
    link_program scene_tests tests/SceneTests.cpp src/SceneUnity.cpp app/GalleryIO.cpp src/Libraries.cpp
    link_program audio_tests tests/AudioTests.cpp src/Miniaudio.cpp
    link_program import_tests tests/ImportTests.cpp src/SceneUnity.cpp app/Import.cpp src/Libraries.cpp
    exec python3 tools/checks.py "$out" "$target" ;;
esac
