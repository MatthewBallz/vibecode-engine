cmake_minimum_required(VERSION 3.20)
project(vkengine LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

# ---- Dependencies ---------------------------------------------------------
# Vulkan loader (runtime .so). Headers are vendored below.
find_library(VULKAN_LOADER_LIBRARY NAMES vulkan REQUIRED)
find_package(Threads REQUIRED)
find_package(glfw3 QUIET)
if(NOT TARGET glfw)
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(GLFW REQUIRED glfw3)
endif()

find_path(GLM_INCLUDE_DIR glm/glm.hpp REQUIRED)

# Vendored Vulkan-Headers (C + C++ HPP). Prefer system headers if newer, else vendored.
set(VK_HEADERS_DIR ${CMAKE_SOURCE_DIR}/third_party/vulkan-headers/include)
if(NOT EXISTS ${VK_HEADERS_DIR}/vulkan/vulkan.hpp)
  message(FATAL_ERROR "Vulkan headers missing at ${VK_HEADERS_DIR}")
endif()

find_program(GLSLANG_VALIDATOR NAMES glslangValidator REQUIRED)

# ---- Shaders: GLSL -> SPIR-V at build time --------------------------------
set(SHADER_SRC ${CMAKE_SOURCE_DIR}/shaders)
set(SHADER_BIN ${CMAKE_BINARY_DIR}/shaders)
file(GLOB SHADER_FILES ${SHADER_SRC}/*.vert ${SHADER_SRC}/*.frag)
set(SPV_FILES "")
foreach(shader ${SHADER_FILES})
  get_filename_component(name ${shader} NAME)
  set(out ${SHADER_BIN}/${name}.spv)
  add_custom_command(
    OUTPUT ${out}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${SHADER_BIN}
    COMMAND ${GLSLANG_VALIDATOR} -V -e main ${shader} -o ${out}
    DEPENDS ${shader}
    COMMENT "Compiling shader ${name}"
    VERBATIM)
  list(APPEND SPV_FILES ${out})
endforeach()
add_custom_target(vkengine_shaders DEPENDS ${SPV_FILES})

# ---- Engine library + demo executable -------------------------------------
add_library(vkengine_lib STATIC
  src/VulkanContext.cpp
  src/Mesh.cpp
  src/Engine.cpp)
target_include_directories(vkengine_lib PUBLIC
  src
  ${VK_HEADERS_DIR}
  ${GLM_INCLUDE_DIR})
target_link_libraries(vkengine_lib PUBLIC Threads::Threads ${VULKAN_LOADER_LIBRARY})
if(TARGET glfw)
  target_link_libraries(vkengine_lib PUBLIC glfw)
else()
  target_include_directories(vkengine_lib PUBLIC ${GLFW_INCLUDE_DIRS})
  target_link_libraries(vkengine_lib PUBLIC ${GLFW_LIBRARIES})
endif()
target_compile_definitions(vkengine_lib PUBLIC VKENGINE_SHADER_DIR="${SHADER_BIN}")

add_executable(vkengine src/main.cpp)
target_link_libraries(vkengine PRIVATE vkengine_lib)
add_dependencies(vkengine vkengine_shaders)