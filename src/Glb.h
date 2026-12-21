#pragma once
#include "Mesh.h"
#include <filesystem>

namespace vkeng {
struct Geometry {
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
};
Geometry loadGlb(const std::filesystem::path &path);
} // namespace vkeng
