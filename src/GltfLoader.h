#pragma once
#include "Mesh.h"
#include <glm/glm.hpp>
#include <cstdint>
#include <string>
#include <vector>

namespace vkeng {

// One glTF primitive ready to be uploaded as a Mesh. Node transforms, the node
// hierarchy and active morph-target weights are baked into the vertices, so the
// caller only needs to apply an object placement transform.
struct GltfPrimitive {
    std::string name;
    std::string texturePath;      // resolved baseColorTexture path; empty = untextured
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    glm::vec4 baseColor{1.0f};    // linear baseColorFactor (RGBA)
    float alphaCutoff = 0.0f;     // > 0 for alphaMode MASK, 0 for opaque/blend
    float shininess = 24.0f;      // Blinn-Phong fallback derived from roughnessFactor
    float specular = 0.12f;       // Blinn-Phong fallback
};

struct GltfModel {
    std::vector<GltfPrimitive> primitives;
};

// Load a glTF 2.0 JSON file with external .bin buffers and external image files.
// Supported: TRIANGLES primitives, POSITION/NORMAL/TEXCOORD_0 (any component
// type), uint8/16/32 indices, node matrices or TRS hierarchies, baseColorFactor,
// baseColorTexture, alphaMode MASK and morph target weights.
// Not supported (ignored): normal/metallic/roughness textures, alphaMode BLEND
// and KHR_* material extensions (e.g. KHR_materials_transmission).
bool loadGltf(const std::string &path, GltfModel &model, std::string *error = nullptr);

} // namespace vkeng
