#pragma once
#include "Camera.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cmath>
#include <istream>
#include <ostream>
#include <string>
#include <vector>

namespace vkeng {
struct Bounds {
    glm::vec3 lo, hi;
    Bounds transformed(glm::mat4 m) const {
        glm::vec3 c = m * glm::vec4((lo + hi) * .5f, 1);
        auto h = (hi - lo) * .5f;
        glm::vec3 r = glm::abs(glm::vec3(m[0])) * h.x + glm::abs(glm::vec3(m[1])) * h.y +
                      glm::abs(glm::vec3(m[2])) * h.z;
        return {c - r, c + r};
    }
    bool overlaps(Bounds b) const {
        return glm::all(glm::lessThan(lo, b.hi)) && glm::all(glm::greaterThan(hi, b.lo));
    }
    // Parametric slab test. Keep direction unnormalized after transforming the ray.
    float hit(glm::vec3 p, glm::vec3 d) const {
        float a = 0, b = 1e6f;
        for (int i = 0; i < 3; i++) {
            if (std::abs(d[i]) < 1e-7f) {
                if (p[i] < lo[i] || p[i] > hi[i])
                    return -1;
                continue;
            }
            float u = (lo[i] - p[i]) / d[i], v = (hi[i] - p[i]) / d[i];
            a = std::max(a, std::min(u, v));
            b = std::min(b, std::max(u, v));
            if (a > b)
                return -1;
        }
        return a;
    }
};
// Sweep one axis at a time to allow sliding and prevent fast bodies crossing thin walls.
inline float sweepAxis(Bounds body, int axis, float delta, const std::vector<Bounds> &solids) {
    for (auto &b : solids) {
        int u = (axis + 1) % 3, v = (axis + 2) % 3;
        if (body.lo[u] >= b.hi[u] || body.hi[u] <= b.lo[u] || body.lo[v] >= b.hi[v] || body.hi[v] <= b.lo[v])
            continue;
        if (delta > 0 && body.hi[axis] <= b.lo[axis])
            delta = std::min(delta, std::max(0.f, b.lo[axis] - body.hi[axis] - .00001f));
        if (delta < 0 && body.lo[axis] >= b.hi[axis])
            delta = std::max(delta, std::min(0.f, b.hi[axis] - body.lo[axis] + .00001f));
    }
    return delta;
}
struct Player {
    glm::vec3 feet{0, 0, 3.8f};
    float vy = 0;
    bool grounded = true;
    static constexpr float step = 1.f / 120;
    Bounds body() const { return {feet - glm::vec3(.19f, 0, .19f), feet + glm::vec3(.19f, 1.76f, .19f)}; }
    void tick(glm::vec3 velocity, bool jump, const std::vector<Bounds> &solids) {
        if (jump && grounded)
            vy = 4.8f;
        vy -= 13.f * step;
        velocity.y = vy;
        grounded = false;
        for (int axis : {0, 2, 1}) {
            float delta = velocity[axis] * step;
            if (delta == 0)
                continue;
            float moved = sweepAxis(body(), axis, delta, solids);
            feet[axis] += moved;
            if (axis == 1 && moved != delta) {
                grounded = delta < 0;
                vy = 0;
            }
        }
        feet.x = glm::clamp(feet.x, -6.8f, 6.8f);
        feet.z = glm::clamp(feet.z, -5.65f, 6.8f);
        if (feet.y <= 0) {
            feet.y = vy = 0;
            grounded = true;
        }
    }
};
} // namespace vkeng
