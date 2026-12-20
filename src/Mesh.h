#pragma once
#include <vulkan/vulkan.hpp>
#include <glm/glm.hpp>
#include "World.h"
#include <vector>
#include <cstdint>
#include "VulkanContext.h"

namespace vkeng {

struct Vertex {
    glm::vec3 pos;
    glm::vec3 normal;
    glm::vec2 uv;
    glm::vec3 tint{1.0f};
};

// Mirrors the ObjectUBO block in the shaders (std140, 96 bytes).
struct ObjectUBO {
    glm::mat4 model;     // 64
    glm::vec4 color;     // 16  xyz albedo, w alpha
    glm::vec4 material;  // 16  x shininess, y specular intensity
};
static_assert(sizeof(ObjectUBO) == 96, "ObjectUBO must be 96 bytes");

struct MeshInitInfo {
    bool overlay = false;
    VulkanContext* ctx = nullptr;
    vk::DescriptorPool descriptorPool{};
    vk::DescriptorSetLayout objectSetLayout{}; // set 1: UBO + combined image sampler
    vk::ImageView textureView{};
    vk::Sampler sampler{};
};

// A drawable object: vertex/index buffers, a per-object uniform buffer, and the
// descriptor set binding them together with a texture.
class Mesh {
public:
    bool init(const MeshInitInfo& info, const std::vector<Vertex>& vertices,
              const std::vector<uint32_t>& indices);
    void destroy();

    void setModel(glm::mat4 m) { model_ = m; dirty_ = true; }
    void setColor(glm::vec4 c) { color_ = c; dirty_ = true; }
    void setMaterial(float shininess, float specular) {
        shininess_ = shininess; specular_ = specular; dirty_ = true;
    }
    void setIllustrated() { illustrated_ = true; dirty_ = true; }
    Bounds bounds() const { return bounds_; }
    void setVisible(bool visible) { visible_ = visible; }
    bool visible() const { return visible_; }
    void setTexture(vk::ImageView view, vk::Sampler sampler);

    uint32_t indexCount() const { return indexCount_; }
    vk::DescriptorSet descriptorSet() const { return descriptorSet_; }
    vk::Buffer vertexBuffer() const { return vertexBuffer_; }
    vk::Buffer indexBuffer() const { return indexBuffer_; }
    glm::mat4 model() const { return model_; }

    // ---- procedural geometry (fill verts/idx) ----
    static void makeCube(std::vector<Vertex>& verts, std::vector<uint32_t>& idx, float size = 1.0f);
    static void makeSphere(std::vector<Vertex>& verts, std::vector<uint32_t>& idx,
                           float radius, uint32_t sectors, uint32_t stacks);
    static void makePlane(std::vector<Vertex>& verts, std::vector<uint32_t>& idx,
                          float size, uint32_t subdiv);
    // Axis-aligned quad in the XY plane facing +Z. Top vertices map to v=0 so an
    // image uploaded top-row-first (stb order) appears upright, not mirrored.
    static void makeQuad(std::vector<Vertex>& verts, std::vector<uint32_t>& idx,
                         float width, float height);
    // Append an axis-aligned box (center + full size) with per-face normals/UVs.
    static void appendBox(std::vector<Vertex>& verts, std::vector<uint32_t>& idx,
                          glm::vec3 center, glm::vec3 size);

private:
    friend class Engine;
    void uploadUniforms();
    Bounds bounds_{};
    bool visible_ = true, dirty_ = true;
    bool overlay_ = false;
    void* mappedVertices_ = nullptr;
    std::vector<Vertex> pendingVertices_;

    VulkanContext* ctx_ = nullptr;
    vk::Buffer vertexBuffer_{};
    vk::Buffer indexBuffer_{};
    uint32_t indexCount_ = 0;
    vk::Buffer objectUBO_{};
    void* objectUBOMapped_ = nullptr;
    vk::DescriptorSet descriptorSet_{};
    vk::ImageView textureView_{};
    vk::Sampler sampler_{};
    bool illustrated_ = false;
    bool destroyed_ = false;

    glm::mat4 model_ = glm::mat4(1.0f);
    glm::vec4 color_ = {1.0f, 1.0f, 1.0f, 1.0f};
    float shininess_ = 32.0f;
    float specular_ = 0.5f;
};

} // namespace vkeng