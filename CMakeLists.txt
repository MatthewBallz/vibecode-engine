cmake_minimum_required(VERSION 3.22)
project(vkengine
    VERSION 1.0.0
    DESCRIPTION "Cross-platform Vulkan C++20 3D engine"
    LANGUAGES CXX)

# ---- Global settings -------------------------------------------------------
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Single-config generators default to Release; multi-config (VS) ignore this.
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# ---- Dependencies ----------------------------------------------------------
# Vulkan loader (runtime library). The C/C++ headers are vendored below so the
# build is self-contained and version-matched to the loader.
find_library(VULKAN_LOADER_LIBRARY NAMES vulkan vulkan-1 REQUIRED)

find_package(Threads REQUIRED)

# GLFW windowing. Prefer an imported CMake target; fall back to pkg-config.
find_package(glfw3 QUIET)
if(NOT TARGET glfw3::glfw3 AND NOT TARGET glfw)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(GLFW REQUIRED glfw3)
endif()

# GLM (header-only math).
find_path(GLM_INCLUDE_DIR glm/glm.hpp REQUIRED)

# Vendored Vulkan-Headers and stb_image.
set(VK_HEADERS_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/vulkan-headers/include)
set(STB_DIR        ${CMAKE_CURRENT_SOURCE_DIR}/third_party/stb)
if(NOT EXISTS ${VK_HEADERS_DIR}/vulkan/vulkan.hpp)
    message(FATAL_ERROR "Vulkan headers missing at ${VK_HEADERS_DIR}")
endif()

# GLSL -> SPIR-V compiler (either is accepted).
find_program(GLSLANG_VALIDATOR NAMES glslangValidator)
find_program(GLSLC            NAMES glslc)
if(NOT GLSLANG_VALIDATOR AND NOT GLSLC)
    message(FATAL_ERROR "No GLSL compiler found; install glslangValidator or glslc (Vulkan SDK)")
endif()

# ---- Shaders: GLSL -> SPIR-V at build time --------------------------------
set(SHADER_SRC ${CMAKE_CURRENT_SOURCE_DIR}/shaders)
set(SHADER_BIN ${CMAKE_BINARY_DIR}/shaders)
file(GLOB SHADER_FILES CONFIGURE_DEPENDS ${SHADER_SRC}/*.vert ${SHADER_SRC}/*.frag)
set(SPV_FILES "")
foreach(shader ${SHADER_FILES})
    get_filename_component(name ${shader} NAME)
    set(out ${SHADER_BIN}/${name}.spv)
    if(GLSLANG_VALIDATOR)
        set(spirv_cmd ${GLSLANG_VALIDATOR} -V -e main ${shader} -o ${out})
    else()
        set(spirv_cmd ${GLSLC} ${shader} -o ${out})
    endif()
    add_custom_command(
        OUTPUT  ${out}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${SHADER_BIN}
        COMMAND ${spirv_cmd}
        DEPENDS ${shader}
        COMMENT "Compiling shader ${name}"
        VERBATIM)
    list(APPEND SPV_FILES ${out})
endforeach()
add_custom_target(vkengine_shaders DEPENDS ${SPV_FILES})

# ---- Warning helper --------------------------------------------------------
function(vkengine_set_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /bigobj /utf-8)
        # Keep Windows headers from leaking min/max macros into std code.
        target_compile_definitions(${target} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra)
    endif()
endfunction()

# ---- Engine library --------------------------------------------------------
add_library(vkengine STATIC
    src/VulkanContext.cpp
    src/Texture.cpp
    src/ImageLoader.cpp
    src/Mesh.cpp
    src/GltfLoader.cpp
    src/Engine.cpp)

# First-party sources warn normally; vendored headers are SYSTEM so their own
# diagnostics (e.g. Clang -Wdeprecated-copy from Vulkan-HPP) stay out of the build.
target_include_directories(vkengine PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_include_directories(vkengine SYSTEM PUBLIC
    ${VK_HEADERS_DIR}
    ${GLM_INCLUDE_DIR}
    ${STB_DIR})

target_link_libraries(vkengine PUBLIC Threads::Threads ${VULKAN_LOADER_LIBRARY})
if(TARGET glfw3::glfw3)
    target_link_libraries(vkengine PUBLIC glfw3::glfw3)
elseif(TARGET glfw)
    target_link_libraries(vkengine PUBLIC glfw)
else()
    target_include_directories(vkengine PUBLIC ${GLFW_INCLUDE_DIRS})
    target_link_libraries(vkengine PUBLIC ${GLFW_LIBRARIES})
endif()

# Baked-in default locations; both overridable at runtime (--shader-dir/--photo).
target_compile_definitions(vkengine PUBLIC VKENGINE_SHADER_DIR="${SHADER_BIN}")

vkengine_set_warnings(vkengine)

# ---- Demo application ------------------------------------------------------
add_executable(vkengine_demo
    app/main.cpp
    app/Editor.cpp
    app/PhotoFollower.cpp
    app/DemoScene.cpp
    app/Character.cpp)

target_link_libraries(vkengine_demo PRIVATE vkengine)
target_compile_definitions(vkengine_demo PRIVATE
    VKENGINE_ASSET_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets")
add_dependencies(vkengine_demo vkengine_shaders)

vkengine_set_warnings(vkengine_demo)

include(CTest)
if(BUILD_TESTING)
    add_executable(world_tests tests/WorldTests.cpp)
    target_link_libraries(world_tests PRIVATE vkengine)
    vkengine_set_warnings(world_tests)
    add_test(NAME world COMMAND world_tests)
endif()
