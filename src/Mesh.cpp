#include "Mesh.h"
#include <cstring>
#include <cmath>
#include <iostream>

namespace vkeng {

namespace {
constexpr float kPi = 3.14159265358979323846f;
}

void Mesh::appendBox(std::vector<Vertex> &verts, std::vector<uint32_t> &idx, glm::vec3 center,
                     glm::vec3 size) {
    const glm::vec3 h = size * 0.5f;
    struct Face {
        glm::vec3 n, u, v;
    };
    const Face faces[6] = {
        {{0, 0, 1}, {1, 0, 0}, {0, 1, 0}},  {{0, 0, -1}, {-1, 0, 0}, {0, 1, 0}},
        {{1, 0, 0}, {0, 0, -1}, {0, 1, 0}}, {{-1, 0, 0}, {0, 0, 1}, {0, 1, 0}},
        {{0, 1, 0}, {1, 0, 0}, {0, 0, -1}}, {{0, -1, 0}, {1, 0, 0}, {0, 0, 1}},
    };
    // Half-extent of the box along a given axis-aligned direction.
    auto extentAlong = [&](glm::vec3 axis) {
        if (std::fabs(axis.x) > 0.5f)
            return h.x;
        if (std::fabs(axis.y) > 0.5f)
            return h.y;
        return h.z;
    };
    for (const auto &f : faces) {
        uint32_t base = static_cast<uint32_t>(verts.size());
        glm::vec3 fc = center + f.n * extentAlong(f.n);
        const float eu = extentAlong(f.u);
        const float ev = extentAlong(f.v);
        glm::vec3 p0 = fc - f.u * eu - f.v * ev;
        glm::vec3 p1 = fc + f.u * eu - f.v * ev;
        glm::vec3 p2 = fc + f.u * eu + f.v * ev;
        glm::vec3 p3 = fc - f.u * eu + f.v * ev;
        verts.push_back({p0, f.n, {0, 0}});
        verts.push_back({p1, f.n, {1, 0}});
        verts.push_back({p2, f.n, {1, 1}});
        verts.push_back({p3, f.n, {0, 1}});
        idx.insert(idx.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
    }
}

void Mesh::makeCube(std::vector<Vertex> &verts, std::vector<uint32_t> &idx, float size) {
    appendBox(verts, idx, glm::vec3(0.0f), glm::vec3(size));
}

void Mesh::makeQuad(std::vector<Vertex> &verts, std::vector<uint32_t> &idx, float width, float height) {
    const glm::vec3 n{0.0f, 0.0f, 1.0f};
    const float hw = width * 0.5f;
    const float hh = height * 0.5f;
    // Top edge (+Y) samples v=0 (the image's top row, given stb's top-first
    // upload) and the bottom edge v=1, so the photo appears upright, not
    // mirrored, once the model transform places it in the world.
    verts.push_back({glm::vec3(-hw, -hh, 0.0f), n, {0.0f, 1.0f}}); // bottom-left
    verts.push_back({glm::vec3(hw, -hh, 0.0f), n, {1.0f, 1.0f}});  // bottom-right
    verts.push_back({glm::vec3(hw, hh, 0.0f), n, {1.0f, 0.0f}});   // top-right
    verts.push_back({glm::vec3(-hw, hh, 0.0f), n, {0.0f, 0.0f}});  // top-left
    idx.insert(idx.end(), {0, 1, 2, 0, 2, 3});
}

void Mesh::makeSphere(std::vector<Vertex> &verts, std::vector<uint32_t> &idx, float radius, uint32_t sectors,
                      uint32_t stacks) {
    for (uint32_t i = 0; i <= stacks; i++) {
        float phi = kPi * static_cast<float>(i) / static_cast<float>(stacks); // 0..pi
        float sinPhi = std::sin(phi), cosPhi = std::cos(phi);
        for (uint32_t j = 0; j <= sectors; j++) {
            float theta = 2.0f * kPi * static_cast<float>(j) / static_cast<float>(sectors);
            glm::vec3 pos{radius * sinPhi * std::cos(theta), radius * cosPhi,
                          radius * sinPhi * std::sin(theta)};
            glm::vec3 normal = (radius > 0) ? glm::normalize(pos) : glm::vec3(0, 1, 0);
            verts.push_back({pos, normal, {static_cast<float>(j) / sectors, static_cast<float>(i) / stacks}});
        }
    }
    uint32_t row = sectors + 1;
    for (uint32_t i = 0; i < stacks; i++) {
        for (uint32_t j = 0; j < sectors; j++) {
            uint32_t a = i * row + j;
            uint32_t b = a + row;
            // Skip degenerate triangles at the poles.
            if (i != 0)
                idx.insert(idx.end(), {a, b, a + 1});
            if (i != stacks - 1)
                idx.insert(idx.end(), {b, b + 1, a + 1});
        }
    }
}

void Mesh::makePlane(std::vector<Vertex> &verts, std::vector<uint32_t> &idx, float size, uint32_t subdiv) {
    for (uint32_t z = 0; z <= subdiv; z++) {
        for (uint32_t x = 0; x <= subdiv; x++) {
            float u = static_cast<float>(x) / subdiv;
            float v = static_cast<float>(z) / subdiv;
            glm::vec3 pos{(u - 0.5f) * size, 0.0f, (v - 0.5f) * size};
            verts.push_back({pos, glm::vec3(0, 1, 0), {u, v}});
        }
    }
    uint32_t row = subdiv + 1;
    for (uint32_t z = 0; z < subdiv; z++) {
        for (uint32_t x = 0; x < subdiv; x++) {
            uint32_t a = z * row + x;
            uint32_t b = a + 1;
            uint32_t c = a + row;
            uint32_t d = c + 1;
            idx.insert(idx.end(), {a, c, b, b, c, d});
        }
    }
}

} // namespace vkeng
