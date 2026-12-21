#pragma once
#include <filesystem>
#include <glm/glm.hpp>

namespace vkeng {
class Engine;
class Mesh;

// Import a static, vertex-painted character with its feet at the local origin.
Mesh *addCharacter(Engine &engine, const std::filesystem::path &path, glm::vec3 origin, float scale,
                   float yawDegrees);
} // namespace vkeng
