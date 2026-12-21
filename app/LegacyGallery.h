#pragma once
#include "World.h"

namespace vkeng {
// Historical on-disk fields only. Runtime transforms live in Scene.h.
struct Pose {
    glm::vec3 position{};
    float yaw = 0, scale = 1;
    bool visible = true;
    uint64_t asset = 0;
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
} // namespace vkeng
