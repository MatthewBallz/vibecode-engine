#pragma once
#include "World.h"
#include <cstdint>
namespace vkeng {
struct Texture;
struct Vertex {
    glm::vec3 pos;
    glm::vec3 normal;
    glm::vec2 uv;
    glm::vec3 tint{1.0f};
};

struct DrawData {
    glm::mat4 model{1};
    glm::vec4 color{1};
    glm::vec4 material{32, .5f, 0, 0};
};
static_assert(sizeof(DrawData) == 96 && sizeof(Vertex) == 44);
class Mesh {
    friend class Engine;
    DrawData draw;
    Bounds box{};
    struct Part {
        uint32_t first, count;
        Texture *texture;
    };
    std::vector<Part> parts;
    size_t batch{};
    uint32_t first{}, count{};
    int32_t base{};
    bool visible = true;

  public:
    void setModel(glm::mat4 m) { draw.model = m; }
    glm::mat4 model() const { return draw.model; }
    void setColor(glm::vec4 c) { draw.color = c; }
    void setMaterial(float shine, float spec) {
        draw.material.x = shine;
        draw.material.y = spec;
    }
    void setIllustrated() { draw.material.z = 1; }
    Bounds bounds() const { return box; }
    void setVisible(bool b) { visible = b; }
    // ---- procedural geometry (fill verts/idx) ----
    static void makeCube(std::vector<Vertex> &verts, std::vector<uint32_t> &idx, float size = 1.0f);
    static void makeSphere(std::vector<Vertex> &verts, std::vector<uint32_t> &idx, float radius,
                           uint32_t sectors, uint32_t stacks);
    static void makePlane(std::vector<Vertex> &verts, std::vector<uint32_t> &idx, float size,
                          uint32_t subdiv);
    // Axis-aligned quad in the XY plane facing +Z. Top vertices map to v=0 so an
    // image uploaded top-row-first (stb order) appears upright, not mirrored.
    static void makeQuad(std::vector<Vertex> &verts, std::vector<uint32_t> &idx, float width, float height);
    // Append an axis-aligned box (center + full size) with per-face normals/UVs.
    static void appendBox(std::vector<Vertex> &verts, std::vector<uint32_t> &idx, glm::vec3 center,
                          glm::vec3 size);
};
} // namespace vkeng
