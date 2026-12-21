#pragma once
#include "Mesh.h"
#include <filesystem>

namespace vkeng {
struct ImageData {
    int width, height;
    std::vector<uint8_t> pixels;
};
struct Geometry {
    struct Part {
        uint32_t first, count;
        int texture;
    };
    std::vector<Part> parts;
    std::vector<ImageData> images;
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
};
Geometry loadGlb(const std::filesystem::path &path);
} // namespace vkeng
