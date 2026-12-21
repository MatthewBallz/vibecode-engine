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
struct Pose {
    glm::vec3 position{};
    float yaw = 0, scale = 1;
    bool visible = true;
    uint64_t asset = 0;
    glm::mat4 matrix() const {
        auto m = glm::translate(glm::mat4(1), position);
        return glm::scale(glm::rotate(m, glm::radians(yaw), {0, 1, 0}), glm::vec3(scale));
    }
    bool operator==(const Pose &) const = default;
};
using Layout = std::vector<Pose>;
inline void writeLayout(std::ostream &out, const Layout &items) {
    out.precision(9);
    bool extended = std::any_of(items.begin(), items.end(), [](auto &p) { return p.asset != 0; });
    out << "VKGALLERY " << (extended ? 2 : 1) << " " << items.size() << '\n';
    for (auto &p : items) {
        out << p.position.x << ' ' << p.position.y << ' ' << p.position.z << ' ' << p.yaw << ' ' << p.scale
            << ' ' << p.visible;
        if (extended)
            out << ' ' << p.asset;
        out << '\n';
    }
}
inline bool readLayout(std::istream &in, Layout &items) {
    std::string magic;
    size_t count;
    int version;
    if (!(in >> magic >> version >> count) || magic != "VKGALLERY" || (version != 1 && version != 2) ||
        count != items.size())
        return false;
    Layout next(count);
    for (auto &p : next) {
        auto &v = p.position;
        if (!(in >> v.x >> v.y >> v.z >> p.yaw >> p.scale >> p.visible) ||
            (version == 2 && !(in >> p.asset)) ||
            !glm::all(glm::lessThanEqual(glm::abs(v), glm::vec3(100))) ||
            !(std::abs(p.yaw) <= 360 && p.scale >= .05f && p.scale <= 5))
            return false;
    }
    in >> std::ws;
    if (!in.eof())
        return false;
    items.swap(next);
    return true;
}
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
