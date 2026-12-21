#include "Scene.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <iomanip>
#include <limits>
#include <stdexcept>
#include <unordered_map>

namespace vkeng {
namespace {
uint64_t generation() {
    static std::atomic<uint64_t> serial{1};
    return serial.fetch_add(1, std::memory_order_relaxed);
}
bool validMatrix(const glm::mat4 &m) {
    for (int col = 0; col < 4; ++col)
        for (int row = 0; row < 4; ++row)
            if (!std::isfinite(m[col][row]))
                return false;
    float det = glm::determinant(glm::mat3(m));
    return std::isfinite(det) && std::abs(det) > 1e-12f;
}
bool close(const glm::mat4 &a, const glm::mat4 &b) {
    for (int i = 0; i < 4; i++)
        if (glm::length(a[i] - b[i]) > 2e-5f * std::max(1.f, glm::length(a[i])))
            return false;
    return true;
}
} // namespace
glm::mat4 Transform::matrix() const {
    return glm::scale(glm::translate(glm::mat4(1), position) * glm::mat4_cast(rotation), scale);
}
std::optional<Transform> Transform::fromMatrix(const glm::mat4 &m) {
    if (!validMatrix(m))
        return {};
    Transform t;
    t.position = m[3];
    glm::mat3 axes(m);
    for (int i = 0; i < 3; i++) {
        t.scale[i] = glm::length(axes[i]);
        if (t.scale[i] < 1e-5f)
            return {};
        axes[i] /= t.scale[i];
    }
    if (glm::determinant(axes) < 0) {
        axes[0] *= -1.f;
        t.scale.x *= -1;
    }
    t.rotation = glm::normalize(glm::quat_cast(axes));
    // A TRS cannot represent shear. Never silently change the world pose.
    if (!validMatrix(t.matrix()) || !close(m, t.matrix()))
        return {};
    return t;
}
bool World::valid(Entity e) const {
    return e && e.index < slots.size() && slots[e.index].generation == e.generation;
}
size_t World::index(Entity e) const {
    if (!valid(e))
        throw std::out_of_range("Stale entity");
    return e.index;
}
Entity World::find(uint64_t persistent) const {
    for (auto e : order)
        if (id(e) == persistent)
            return e;
    return {};
}
Entity World::create(std::string name, Model model, Body body) {
    if (nextId == UINT64_MAX || order.size() >= UINT32_MAX)
        throw std::length_error("Entity IDs exhausted");
    uint32_t i;
    if (freeSlots.empty()) {
        i = uint32_t(slots.size());
        slots.emplace_back();
        properties.emplace_back();
        transforms.emplace_back();
        matrices.emplace_back(1.f);
        models.emplace_back();
        bodies.emplace_back();
        cameras.emplace_back();
        lights.emplace_back();
    } else {
        i = freeSlots.back();
        freeSlots.pop_back();
        transforms[i] = {};
        matrices[i] = glm::mat4(1);
        cameras[i].reset();
        lights[i].reset();
    }
    Entity e{i, generation()};
    slots[i] = {e.generation, nextId++, {}, 0, order.size(), true, true};
    properties[i] = {std::move(name), {}};
    models[i] = std::move(model);
    bodies[i] = {body};
    order.push_back(e);
    return e;
}
void World::renewHandles() {
    // A restored history snapshot must not revive previously issued handles.
    for (auto &e : order)
        slots[e.index].generation = e.generation = generation();
    for (auto &s : slots)
        if (s.parent)
            s.parent.generation = slots[s.parent.index].generation;
}
bool World::update() { return updateRange(0, order.size()); }
bool World::updateRange(size_t first, size_t end) {
    for (size_t n = first; n < end; ++n) {
        auto e = order[n];
        auto i = e.index;
        auto &s = slots[i];
        s.ordinal = n;
        auto p = s.parent;
        s.depth = p ? slots[p.index].depth + 1 : 0;
        s.active = properties[i].active && (!p || slots[p.index].active);
        s.visible = s.active && properties[i].visible && (!p || slots[p.index].visible);
        auto m = transforms[i].matrix();
        matrices[i] = p ? matrices[p.index] * m : m;
        if (!validMatrix(matrices[i]))
            return false;
    }
    return true;
}
bool World::setLocal(Entity e, const Transform &t) {
    auto i = index(e);
    auto len = glm::length(t.rotation);
    if (!std::isfinite(len) || len < 1e-6f || glm::any(glm::lessThan(glm::abs(t.scale), glm::vec3(1e-5f))))
        return false;
    auto old = transforms[i];
    transforms[i] = t;
    transforms[i].rotation /= len;
    auto [first, end] = range(e);
    if (updateRange(first, end))
        return true;
    transforms[i] = old;
    updateRange(first, end);
    return false;
}
bool World::setPosition(Entity e, glm::vec3 position) {
    auto t = local(e);
    auto p = parent(e);
    t.position = p ? glm::vec3(glm::inverse(matrix(p)) * glm::vec4(position, 1)) : position;
    return setLocal(e, t);
}
std::pair<size_t, size_t> World::range(Entity e) const {
    auto d = depth(e);
    size_t first = slots[e.index].ordinal;
    size_t end = first + 1;
    while (end < order.size() && depth(order[end]) > d)
        ++end;
    return {first, end};
}
bool World::reparent(Entity e, Entity p) {
    if (!valid(e) || (p && !valid(p)))
        return false;
    if (parent(e) == p)
        return true;
    for (auto a = p; a; a = parent(a))
        if (a == e)
            return false;
    auto world = matrix(e);
    auto localTRS = Transform::fromMatrix(p ? glm::inverse(matrix(p)) * world : world);
    if (!localTRS || (p && !close(world, matrix(p) * localTRS->matrix())))
        return false;
    auto [first, end] = range(e);
    size_t dest = p ? range(p).second : order.size();
    // Check descendants before committing a hierarchy change.
    auto oldParent = slots[e.index].parent;
    auto oldTransform = transforms[e.index];
    slots[e.index].parent = p;
    transforms[e.index] = *localTRS;
    if (!updateRange(first, end)) {
        slots[e.index].parent = oldParent;
        transforms[e.index] = oldTransform;
        updateRange(first, end);
        return false;
    }
    auto b = order.begin();
    if (dest < first)
        std::rotate(b + dest, b + first, b + end);
    else if (dest > end)
        std::rotate(b + first, b + end, b + dest);
    update();
    return true;
}
void World::erase(Entity e) {
    auto [first, end] = range(e);
    for (size_t n = first; n < end; ++n) {
        auto i = order[n].index;
        slots[i] = {};
        properties[i] = {};
        models[i] = {};
        freeSlots.push_back(i);
    }
    order.erase(order.begin() + first, order.begin() + end);
    for (size_t n = first; n < order.size(); ++n)
        slots[order[n].index].ordinal = n;
}
Entity World::duplicate(Entity e) {
    auto [first, end] = range(e);
    auto oldSize = order.size();
    std::unordered_map<uint32_t, Entity> copies;
    for (auto n = first; n < end; ++n) {
        auto src = order[n];
        auto i = src.index;
        auto copy = create(properties[i].name, models[i], bodies[i].body);
        copies.emplace(i, copy);
        auto j = copy.index;
        properties[j] = properties[i];
        transforms[j] = transforms[i];
        cameras[j] = cameras[i];
        lights[j] = lights[i];
        slots[j].parent = src == e ? parent(src) : copies.at(parent(src).index);
    }
    auto root = copies.at(e.index);
    info(root).name += " copy";
    std::rotate(order.begin() + end, order.begin() + oldSize, order.end());
    update();
    return root;
}

namespace {
using V = glm::vec3;
void put(std::ostream &out, V v) { out << ' ' << v.x << ' ' << v.y << ' ' << v.z; }
bool get(std::istream &in, V &v) { return (in >> v.x >> v.y >> v.z) && std::isfinite(glm::length(v)); }
} // namespace
void writeScene(std::ostream &out, const World &w) {
    out << "VKGALLERY 3 " << w.order.size() << ' ' << w.nextId << '\n'
        << std::setprecision(std::numeric_limits<float>::max_digits10);
    for (Entity e : w.order) {
        auto i = e.index;
        auto &props = w.info(e);
        auto &model = w.model(e);
        auto &t = w.local(e);
        Entity p = w.parent(e);
        out << w.id(e) << ' ' << (p ? w.id(p) : 0) << ' ' << std::quoted(props.name) << ' '
            << std::quoted(props.tag) << ' ' << props.layer << ' ' << props.active << ' ' << props.visible
            << ' ' << std::quoted(model.key) << ' ' << model.snapshot << ' ' << int(w.bodies[i].body);
        put(out, t.position);
        out << ' ' << t.rotation.w << ' ' << t.rotation.x << ' ' << t.rotation.y << ' ' << t.rotation.z;
        put(out, t.scale);
        out << ' ' << (w.cameras[i] ? w.cameras[i]->fov : 0) << ' ' << bool(w.lights[i]);
        if (auto &l = w.lights[i]) {
            put(out, l->direction);
            put(out, l->color);
            put(out, l->ambient);
        }
        out << '\n';
    }
}
bool readScene(std::istream &in, World &result) {
    World w;
    std::string magic;
    uint64_t count, next;
    int version;
    if (!(in >> magic >> version >> count >> next) || magic != "VKGALLERY" || version != 3 || !next ||
        next == UINT64_MAX)
        return false;
    std::unordered_map<uint64_t, Entity> ids;
    std::unordered_map<uint64_t, std::vector<Entity>> children;
    for (uint64_t row = 0; row < count; ++row) {
        uint64_t id, p;
        Properties info;
        Model model;
        int body;
        Transform t;
        float fov;
        bool sun;
        auto &q = t.rotation;
        if (!(in >> id >> p >> std::quoted(info.name) >> std::quoted(info.tag) >> info.layer >> info.active >>
              info.visible >> std::quoted(model.key) >> model.snapshot >> body) ||
            !id || id >= next || ids.contains(id) || info.layer < 0 || info.layer > 31 || body < 0 ||
            body > int(Body::Bouncy) || !get(in, t.position) || !(in >> q.w >> q.x >> q.y >> q.z) ||
            !get(in, t.scale) || !(in >> fov >> sun) || !(fov == 0 || (fov >= 1 && fov <= 175)) ||
            !(std::abs(glm::length(q) - 1) < .001f) || glm::any(glm::lessThan(glm::abs(t.scale), V(1e-5f))))
            return false;
        q = glm::normalize(q);
        Entity e = w.create(info.name, model, Body(body));
        ids.emplace(id, e);
        children[p].push_back(e);
        w.slots[e.index].id = id;
        w.info(e) = info;
        w.transforms[e.index] = t;
        if (fov)
            w.camera(e) = SceneCamera{fov};
        if (sun) {
            Sun l;
            if (!get(in, l.direction) || !get(in, l.color) || !get(in, l.ambient) ||
                glm::length(l.direction) < 1e-5f)
                return false;
            w.light(e) = l;
        }
    }
    in >> std::ws;
    if (!in.eof())
        return false;
    // Iterative traversal also rejects dangling parents and cycles unreachable from roots.
    std::vector<Entity> pending;
    auto enqueue = [&](uint64_t id, Entity parent) {
        auto it = children.find(id);
        if (it == children.end())
            return;
        for (auto c = it->second.rbegin(); c != it->second.rend(); ++c) {
            w.slots[c->index].parent = parent;
            pending.push_back(*c);
        }
    };
    w.order.clear();
    enqueue(0, {});
    while (!pending.empty()) {
        Entity e = pending.back();
        pending.pop_back();
        w.order.push_back(e);
        enqueue(w.id(e), e);
    }
    w.nextId = next;
    if (w.order.size() != count || !w.update())
        return false;
    result = std::move(w);
    return true;
}
} // namespace vkeng
