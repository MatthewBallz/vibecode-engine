#pragma once
// Procedural stylized humanoid characters, built from boxes for the demo
// scene. Geometry is generated in character-local space (feet at y=0, up +y,
// facing +z); callers place a character with charModel() (translate + yaw).
#include <glm/glm.hpp>
#include <vector>
#include <cstdint>
#include "Mesh.h"

namespace vkeng {

enum HairStyle { kHairMessy = 0, kHairSpiky = 1 };

struct CharParams {
    glm::vec3 skin{0.96f, 0.82f, 0.70f};
    glm::vec3 hair{0.10f, 0.11f, 0.16f};
    glm::vec3 pants{0.15f, 0.16f, 0.20f};
    glm::vec3 eyeColor{0.20f, 0.20f, 0.25f};
    float height = 1.8f;
    float build = 0.3f; // 0 = lean/slim .. 1 = bulky/heavy
    HairStyle hairStyle = kHairMessy;
    glm::vec3 pos{0.0f}; // world placement (feet on the ground)
    float yawDeg = 0.0f; // facing rotation around Y
};

// Fill vertex/index buffers for one character part (local space).
void buildCharSkin(const CharParams& p, std::vector<Vertex>& v, std::vector<uint32_t>& i);
void buildCharFace(const CharParams& p, std::vector<Vertex>& v, std::vector<uint32_t>& i);
void buildCharHair(const CharParams& p, std::vector<Vertex>& v, std::vector<uint32_t>& i);
void buildCharPants(const CharParams& p, std::vector<Vertex>& v, std::vector<uint32_t>& i);

// World model matrix: translate to pos, then rotate yawDeg around Y.
glm::mat4 charModel(const CharParams& p);

} // namespace vkeng