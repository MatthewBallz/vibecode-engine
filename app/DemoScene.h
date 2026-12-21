#pragma once
#include <string>
#include <array>

namespace vkeng {
class Engine;
class Mesh;
inline constexpr int figureCount = 6;
using GalleryActors = std::array<Mesh *, figureCount>;

// Build the character gallery with an optional framed reference image.
GalleryActors buildDemoScene(Engine &engine, const std::string &photoPath, const std::string &modelPath);
} // namespace vkeng