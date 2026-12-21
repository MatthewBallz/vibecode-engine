#pragma once
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <cstdint>
#include <iosfwd>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace vkeng {
struct Entity {
    uint32_t index{};
    uint64_t generation{};
    explicit operator bool() const { return generation != 0; }
    bool operator==(const Entity &) const = default;
};
struct Transform {
    glm::vec3 position{};
    glm::quat rotation{1, 0, 0, 0};
    glm::vec3 scale{1};
    glm::mat4 matrix() const;
    static std::optional<Transform> fromMatrix(const glm::mat4 &);
};
struct Properties {
    std::string name, tag;
    int layer = 0;
    bool active = true, visible = true;
};
struct Model {
    std::string key;
    uint64_t snapshot{};
    bool operator==(const Model &) const = default;
};
struct SceneCamera {
    float fov = 45;
};
struct Sun {
    glm::vec3 direction{-.35f, .83f, .63f}, color{.93f, .915f, .91f}, ambient{.35f, .38f, .49f};
};
enum class Body { None, Static, Dynamic, Bouncy };
struct Physics {
    Body body = Body::None;
    glm::vec3 velocity{};
};

// Handles are valid only in the world that issued them. The hierarchy is a
// preorder list, so each subtree occupies a contiguous range in that list.
class World {
    struct Slot {
        uint64_t generation{}, id{};
        Entity parent{};
        unsigned depth{};
        size_t ordinal{};
        bool active{}, visible{};
    };
    std::vector<Slot> slots;
    std::vector<uint32_t> freeSlots;
    std::vector<Entity> order;
    std::vector<Properties> properties;
    std::vector<Transform> transforms;
    std::vector<glm::mat4> matrices;
    std::vector<Model> models;
    std::vector<Physics> bodies;
    std::vector<std::optional<SceneCamera>> cameras;
    std::vector<std::optional<Sun>> lights;
    uint64_t nextId = 1;
    size_t index(Entity) const;
    bool updateRange(size_t first, size_t end);
    std::pair<size_t, size_t> range(Entity) const;
    friend bool readScene(std::istream &, World &);
    friend void writeScene(std::ostream &, const World &);

  public:
    Entity create(std::string name, Model model = {}, Body body = Body::None);
    bool valid(Entity e) const;
    uint64_t id(Entity e) const { return slots[index(e)].id; }
    Entity find(uint64_t id) const;
    Entity parent(Entity e) const { return slots[index(e)].parent; }
    unsigned depth(Entity e) const { return slots[index(e)].depth; }
    std::span<const Entity> entities() const { return order; }
    Properties &info(Entity e) { return properties[index(e)]; }
    const Properties &info(Entity e) const { return properties[index(e)]; }
    const Model &model(Entity e) const { return models[index(e)]; }
    Physics &physics(Entity e) { return bodies[index(e)]; }
    std::optional<SceneCamera> &camera(Entity e) { return cameras[index(e)]; }
    std::optional<Sun> &light(Entity e) { return lights[index(e)]; }
    const Transform &local(Entity e) const { return transforms[index(e)]; }
    const glm::mat4 &matrix(Entity e) const { return matrices[index(e)]; }
    bool active(Entity e) const { return slots[index(e)].active; }
    bool visible(Entity e) const { return slots[index(e)].visible; }
    bool setLocal(Entity, const Transform &);
    bool setPosition(Entity, glm::vec3 worldPosition);
    bool reparent(Entity, Entity newParent);
    Entity duplicate(Entity);
    void erase(Entity);
    bool update();
    void renewHandles();
};
void writeScene(std::ostream &, const World &);
bool readScene(std::istream &, World &);
} // namespace vkeng
