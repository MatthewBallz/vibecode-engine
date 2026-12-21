# vkengine

A cross-platform 3D engine written in modern **C++20** on top of **Vulkan**,
with a small demonstration scene. It renders forward-shaded (Blinn-Phong)
geometry with an sRGB-correct color pipeline, mipmapped textures, and both a
windowed (GLFW) and a headless offscreen path.

![Rendered demo scene](render.png)

*Cobalt and Ember in the Vulkan gallery, with the original framed reference, Matchpoint, Orbit, Pip and Relay.*

## Character models

The six static figures in `assets/models/` use linearized vertex paint, baked ambient
occlusion and a soft cel shader. Cobalt has 172,168 triangles and Ember has 188,592.

The two bare-chested athletes share a platform. Cobalt leans forward and
looks up to his left while Ember rests his right hand on Cobalt's shoulder.
Both meshes have a fixed pose without skeletons or animations. Pass
`--close-up` for a waist-up view in either windowed or headless mode. Drag with the left
mouse button to orbit. Use the wheel to inspect faces and outfit details.

The side plinths hold Matchpoint, a tennis-ball bird with individual felt
fibres (190,552 triangles), and Orbit, an astronaut bust (238,078 triangles).
Launch the demo with `--bird` or `--astronaut` to orbit either model.
These views also work with `--headless --out portrait.png`.

The front pair are Pip, a tabby kitten with tapered fur and whiskers
(243,350 triangles), and Relay, a cyborg bust with layered face plates
(241,412 triangles). Use `--kitten` or `--cyborg` for their portrait cameras.
Older four-figure layouts load with the two new figures in their default slots.

The demo reads binary little-endian PLY files with exactly these vertex properties
in order: six floats (x, y, z, nx, ny, nz), then three sRGB bytes (red, green,
blue). Faces are triangles with a byte count and three unsigned 32-bit indices.
The local up axis is +Y, forward is +Z, and the feet sit at y=0. The placement
and scale of each figure are set in `app/DemoScene.cpp`.

## Poly Haven exhibits

Six high-detail CC0 models from [Poly Haven](https://polyhaven.com) are placed
around the room with the engine's own glTF 2.0 loader (`src/GltfLoader.cpp`):
the **Gothic Statue** in the back-left corner, **Potted Plant 01** beside the
left plinth, **Potted Plant 02** behind the right plinth, **Marble Bust 01** on
a corner column, the **Horse Statue** on the tall left pedestal and the vintage
**Camera 01** on the tall right pedestal. All six are visible from the default
gallery camera as well as from Play mode. They are static scenery: the editor's
selectable slots still contain only the original six figures and the box/sphere
primitives, and the exhibits are not saved in `gallery.vks`.

The 2K glTF files live in `assets/models/polyhaven/<id>/`; authors, sources and
the exact modifications (RGBA leaf cut-outs for the plants) are listed in
`assets/models/polyhaven/CREDITS.md`.

## Photo companion (Play mode)

A second picture — the chat screenshot `assets/textures/follower.png` — floats
in the world during Play mode as an unlit billboard next to the player's view.
It eases after the player as they walk, run, turn and jump, gently bobs, always
faces the camera, and slides closer to the eye when the room bounds would clip
it. It is hidden in Edit mode and snaps into place when Play starts. In
windowed mode press `Tab` to enter Play, or pass `--play` to start there
directly (also works with `--headless --play --out play.png`).

---

## Features

- **Vulkan renderer** — instance / physical & logical device / queue selection,
  a windowed swapchain path and a headless offscreen path that shares the same
  render pass, pipeline and scene code.
- **Correct color pipeline** — color textures are uploaded as `*_SRGB` so the
  sampler decodes to linear light, lighting runs in linear space, and the
  fragment shader re-encodes with the exact sRGB transfer function (no double
  gamma, no washed-out colors).
- **RAII resource management** — `Texture`, `Mesh`, `Engine` and `VulkanContext`
  own and release their GPU resources deterministically; buffer memory is
  tracked so a recycled `VkBuffer` handle can never resolve to freed memory.
- **Mipmapped, filtered textures** — full mip chains generated on the GPU via
  blits, trilinear min/mag filtering, configurable addressing.
- **Universal image loading** — PNG / JPEG / BMP / TGA decoded with
  [`stb_image`](https://github.com/nothings/stb); images are read from disk at
  startup, so a texture can be swapped without recompiling.
- **glTF 2.0 model loading** — a compact built-in loader (`src/GltfLoader.cpp`)
  reads external `.bin` buffers and image files, node hierarchies and morph
  targets, bakes world transforms into the vertices and maps PBR base colour
  and roughness/metallic factors onto the Blinn-Phong shader. Materials support
  `alphaMode: "MASK"` via an alpha-cutoff discard.
- **Photo companion** — an unlit world-space billboard that trails the player
  in Play mode.
- **Procedural geometry** — cube, sphere, plane, quad and box builders.
- **Scene editor and play mode** with flight, picking, undo, local scene files and fixed-step collisions.
- **Window-resize handling** — the swapchain, depth target and framebuffers are
  recreated on resize; the projection aspect tracks the live render target.
- **Anti-aliasing** uses 4× MSAA when both the color and depth formats support it,
  falling back to 2× or 1×. Both render paths log the pixel dimensions and sample count.
- **Synchronization** uses one frame in flight for the shared targets and uniform
  buffer, with one presentation semaphore per swapchain image.
- **Headless rendering** for verification / CI — renders to PNG or PPM without
  a window, with an optional camera turntable (`--animate`).
- **Cross-platform** — Linux (GCC/Clang, X11/Wayland via GLFW) and Windows
  (MSVC / Visual Studio 2022), one code base, CMake presets for both.
- **Build-time shader compilation** — GLSL → SPIR-V via `glslangValidator` or
  `glslc`.

## Architecture

```
vkengine/
├── CMakeLists.txt          # engine library + demo app, presets-driven
├── CMakePresets.json       # GCC/Clang (Ninja) + MSVC (VS2022), Debug/Release
├── shaders/                # mesh.vert / mesh.frag  ->  SPIR-V at build time
├── assets/models/          # six static gallery PLY meshes + polyhaven/ (glTF exhibits, CC0)
├── assets/textures/        # andrey.png (framed photograph), follower.png (Play companion)
├── src/                    # ---- engine library (target: vkengine) ----
│   ├── VulkanContext.{h,cpp}  # instance, device, queues, memory, buffers
│   ├── Texture.{h,cpp}        # RAII image/view/sampler, sRGB, mipmaps
│   ├── ImageLoader.{h,cpp}    # stb_image PNG/JPEG decode -> RGBA8
│   ├── Mesh.{h,cpp}           # vertex/index/UBO + descriptor set, geometry
│   ├── GltfLoader.{h,cpp}     # glTF 2.0 JSON + external .bin/image loader
│   ├── Engine.{h,cpp}         # scene, pipeline, swapchain/offscreen, frames
│   └── Camera.h               # orbit camera, view/projection matrices
├── app/                    # ---- demo application (target: vkengine_demo) ----
│   ├── main.cpp               # CLI, window loop, image output
│   ├── Character.{h,cpp}      # vertex-painted PLY reader
│   ├── PhotoFollower.{h,cpp}  # Play-mode billboard companion
│   └── DemoScene.{h,cpp}      # gallery, figures, props, exhibits and camera
└── third_party/
    ├── vulkan-headers/     # vendored Vulkan-Headers (C + C++ HPP)
    └── stb/                # vendored stb_image / stb_image_write
```

**Binding model.** Set 0 holds the scene uniform block (view/projection, light,
ambient); set 1 holds a per-object uniform block (model, albedo, material flags
such as unlit and alpha cutoff) plus a combined image sampler. One graphics
pipeline draws every mesh.

**Two render targets, one code path.** Windowed mode renders into the swapchain
and presents; headless mode renders into an offscreen image and copies it into
a host-visible readback buffer. Both use the same render pass, pipeline and
`recordSceneDraws`, so what you verify headless is what you see windowed.

## Dependencies

| Dependency | Purpose | Notes |
|---|---|---|
| Vulkan loader | runtime | `vulkan-icd-loader` / Windows Vulkan runtime |
| GLFW 3 | windowing, input | X11/Wayland on Linux |
| GLM | math (header-only) | |
| Vulkan-Headers | Vulkan C/C++ API | **vendored** (`third_party/vulkan-headers`) |
| stb_image / stb_image_write | image load / PNG output | **vendored** (`third_party/stb`) |
| CMake ≥ 3.22, Ninja | build | |
| C++20 compiler | GCC / Clang / MSVC 2022 | |
| `glslangValidator` **or** `glslc` | GLSL → SPIR-V | ships with the Vulkan SDK |

Linux (package names; adjust to your distro):

```sh
# Arch
sudo pacman -S vulkan-icd-loader glfw-sdk glm glslang cmake ninja
# Debian/Ubuntu
sudo apt install libvulkan1 libglfw3 libglm-dev glslang-tools cmake ninja-build
```

Windows: install the [Vulkan SDK](https://vulkan.lunarg.com/) (loader +
`glslangValidator` + headers) and provide GLFW and GLM, e.g. via
[vcpkg](https://vcpkg.io) (`vcpkg install glfw3 glm`) or your package manager
of choice.

## Building

Using the presets (recommended):

```sh
# Linux — GCC or Clang, Debug or Release
cmake --preset linux-gcc-release
cmake --build --preset linux-gcc-release
# variants: linux-gcc-debug, linux-clang-debug, linux-clang-release

# Windows — MSVC / Visual Studio 2022 (x64), from a VS developer prompt
cmake --preset windows-msvc-release
cmake --build --preset windows-msvc-release --config Release
```

Or drive CMake directly:

```sh
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

The executable is `vkengine_demo`; the engine is the static library `vkengine`.

## Running

```sh
# Windowed (default 2560x1440)
./build/linux-gcc-release/vkengine_demo

# Headless render to PNG (no window) — e.g. the 2560x1440 showcase frame
./build/linux-gcc-release/vkengine_demo --headless --out render.png --width 2560 --height 1440

# Camera turntable: N frames, orbiting <deg> per frame
./build/linux-gcc-release/vkengine_demo --headless --frames 60 --animate 6 --out turn.png

# Windowed self-check (renders, resizes the window, exits 0)
./build/linux-gcc-release/vkengine_demo --smoke-test

# Start directly in Play mode (windowed) or render a Play-mode frame headless
./build/linux-gcc-release/vkengine_demo --play
./build/linux-gcc-release/vkengine_demo --headless --play --out play.png
```

### Command-line options

| Flag | Meaning |
|---|---|
| `--headless` | render offscreen instead of opening a window |
| `--out <path>` | output image; `.png` (default) or `.ppm` |
| `--fullscreen` | use the current video mode of the primary display |
| `--width` / `--height` | render size (default 2560×1440) |
| `--frames <n>` | number of frames to render headless (default 1) |
| `--animate <deg>` | headless: orbit the camera this many degrees per frame |
| `--photo <path>` | override the photograph file |
| `--follower <path>` | override the Play-mode companion picture file |
| `--play` | start in first-person Play mode (also with `--headless`) |
| `--shader-dir <path>` | override where SPIR-V is loaded from |
| `--smoke-test` | windowed self-check: render, resize, render, exit |

### Controls (windowed)

Start in Edit mode. Press `N` to place a sphere in front of the camera,
then `Tab` to play. Look down at the sphere and press `E` to push it. In Play
the chat screenshot companion floats beside your view, trailing you as you
move and jump. Returning to Edit restores the original camera, the
pre-play object positions and hides the companion.

| Input | Action |
|---|---|
| F1 / H | Toggle help / hide or show all overlays |
| Tab | Switch between the editor and first-person play |
| WASD / Shift | Move relative to the camera / move faster (walk 2.55 m/s, run 5 m/s in Play) |
| Space / E in Play | Jump / push a box or sphere within 3.5 units |
| Hold right mouse / Q or E in Edit | Look around / fly down or up |
| Left drag / middle drag | Orbit / pan |
| Wheel | Zoom, or adjust flight speed while holding right mouse |
| Click / 1–6 | Select by bounds / select Cobalt, Ember, Orbit, Matchpoint, Pip or Relay |
| F / Home | Frame selection / restore startup camera |
| Shift + left drag / arrow keys | Move on the horizontal plane / nudge along world X and Z |
| Page Up / Page Down / G | Raise / lower / place on the floor |
| R / Shift + R | Rotate 15 degrees around Y in either direction |
| Minus / equals | Shrink / enlarge uniformly |
| B / N / Delete | Add a box / add a sphere / hide the selected object |
| Ctrl + Z / Ctrl + Y | Undo / redo, up to 64 edits |
| Backspace | Restore the original layout, undoable |
| F5 / F9 | Save / load `gallery.vks` in the current working directory |
| Esc | Close help, release mouse, leave Play, or quit from Edit |

The editor has six box and six sphere slots. Save files store the visibility,
position, yaw and scale of each slot and figure. Loading is explicit. The stage,
picture, Poly Haven exhibits (pedestals, pots and statue are solid in Play) and
baked contact shading stay fixed. Play uses 120 Hz axis-aligned box
collisions, including approximations for spheres and characters. Place objects
clear of other geometry and keep the player spawn at (0, 0, 3.8) clear.
Losing window focus exits Play and releases mouse capture.

Run `ctest --test-dir build/linux-gcc-release --output-on-failure` for the CPU
checks. The demo flag `--editor-check --out editor.png` exercises editing and
play offscreen and writes a frame with help visible. Ordinary headless renders
remain free of overlays.

## Replacing the photograph

The framed picture is loaded from disk at startup, so you can swap it **without
recompiling**:

1. Replace `assets/textures/andrey.png` (any PNG/JPEG the engine can decode).
2. Re-run the program.

The image is mapped onto a fixed **16:9** quad, so a 16:9 source fills it
exactly; a different aspect ratio is stretched to fit. To use an alternate file
without touching `assets/`, pass `--photo /path/to/image.png`. The on-disk
image is only ever read — never modified or transmitted.

The Play-mode companion card is likewise read from
`assets/textures/follower.png` at startup (or `--follower <path>`); it is drawn
at its native aspect ratio on an unlit billboard, so replacing the file swaps
the companion without recompiling.

## glTF loader scope

`src/GltfLoader.cpp` is intentionally small and tailored to static exhibit
props. It supports glTF 2.0 JSON with external `.bin` buffers and external
image files, accessors of any component type (normalized or not, interleaved),
`POSITION` / `NORMAL` / `TEXCOORD_0`, uint8/16/32 indices, node `matrix` or
TRS hierarchies, linear-blend morph targets driven by active weights,
`baseColorFactor` + `baseColorTexture`, and `alphaMode: "MASK"` (the cutoff is
passed to the shader, which discards by `baseColorFactor.a * texture.a`).
Because the renderer is forward Blinn-Phong rather than metallic-roughness
PBR, `roughnessFactor`/`metallicFactor` are mapped to shininess/specular
strength and normal/roughness textures are ignored. Not supported: `data:` URI
buffers/images, sparse accessors, compressed meshes, skinning/animation,
alpha blending (BLEND renders opaque) and material extensions; any
`extensionsRequired` entry rejects the file.

## Limitations

- **No Vulkan Validation Layer in the development environment used here.** The
  Khronos validation layer is not installed and cannot be added without system
  privileges, so correctness was verified by a clean `-Wall -Wextra` build
  (GCC *and* Clang, Debug *and* Release), an ASan/UBSan/LSan run (no engine-code
  leaks or UB), and headless/windowed runtime tests. The engine already enables
  `VK_LAYER_KHRONOS_validation` automatically when it is present.
- **Windows/MSVC support is written for but not executed here** — the
  development machine is Linux, so the MSVC path is untested on real hardware.
- Single physical device (discrete-GPU preferred); no multi-GPU.
- No device-loss / surface-loss recovery beyond swapchain recreation.
- Forward Blinn-Phong and illustrated shading: no shadow maps, no PBR/IBL, no post-processing.
- Headless mode still requires a working Vulkan device (no software fallback
  unless one such as lavapipe is installed).

## Roadmap

- Shadow maps and a deferred or clustered forward+ path.
- PBR materials with image-based lighting.
- Device-loss and surface-loss recovery.
- GPU-driven culling and instancing.
- Compressed texture formats (KTX2/Basis).
- A CI job that runs the headless renderer under the validation layer.
- Gamepad input and a richer demo scene.

## Third-party licenses

Vulkan-Headers are Apache-2.0; stb_image / stb_image_write are public domain
(UFL-1.0 / Unlicense); GLFW is Zlib/libpng; GLM is Happy-Browse/Brown. See the
respective headers for details.

The Poly Haven models in `assets/models/polyhaven/` are CC0 1.0 (public
domain); see `assets/models/polyhaven/CREDITS.md` for authors and sources.