#include "LegacyGallery.h"
#include "DemoScene.h"
#include <iostream>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <source_location>
using namespace vkeng;
using V = glm::vec3;
void check(bool v, std::source_location where = std::source_location::current()) {
    if (!v)
        throw std::runtime_error("Scene check failed at line " + std::to_string(where.line()));
}
bool near(glm::mat4 a, glm::mat4 b) {
    for (int i = 0; i < 4; i++)
        if (glm::distance(a[i], b[i]) > 1e-4f)
            return false;
    return true;
}
std::string save(const World &world) {
    std::ostringstream stream;
    writeScene(stream, world);
    return stream.str();
}
World example() {
    World w;
    for (auto name : {"Cobalt", "Ember", "Orbit", "Matchpoint", "Pip", "Relay"})
        w.create(name, {name}, Body::Static);
    return w;
}
void legacy() {
    World out, base = example();
    for (size_t count : {16, 18, 24}) {
        Layout poses(count);
        for (auto &p : poses)
            p.visible = false;
        auto first = count == 16 ? 4 : 6;
        poses[0].visible = true;
        poses[first] = {{1, 2, 3}, 90, 2, true};
        poses[first + 1].visible = true;
        if (count == 24)
            poses[first + 2] = {{}, 0, 1, true, UINT64_MAX};
        std::stringstream s;
        writeLayout(s, poses);
        check(readGallery(s, base, out));
        check(out.entities().size() == (count == 24 ? 9 : 8));
        check(!out.active(out.entities()[1]));
        check(out.physics(out.entities()[6]).body == Body::Dynamic);
        check(out.physics(out.entities()[7]).body == Body::Bouncy);
        if (count == 24)
            check(out.model(out.entities()[8]).snapshot == UINT64_MAX);
    }
}
int main(int argc, char **argv) {
    World w;
    check(w.entities().empty());
    Entity stale = w.create("Discard");
    auto oldId = w.id(stale);
    w.erase(stale);
    auto root = w.create("Root");
    check(stale.index == root.index && !w.valid(stale) && !w.find(oldId));
    bool rejected = false;
    try {
        w.info(stale).name = "stale";
    } catch (const std::out_of_range &) {
        rejected = true;
    }
    check(rejected && w.info(root).name == "Root");
    auto model = w.create("Model \"A\"", {"import", 123}, Body::Static);
    w.info(model).tag = "imported mesh";
    w.info(model).layer = 12;
    auto joint = w.create("Grip", {"box"}, Body::Dynamic);
    auto other = w.create("Other");
    w.camera(root) = SceneCamera{65};
    w.light(joint) = Sun{};
    check(w.setLocal(root, {{2, 5, -4}, glm::quat(V(.1f, .2f, .3f)), V(2)}));
    check(w.setLocal(model, {{3, -1, 8}, glm::quat(V(.25f, .2f, .8f)), {1, 2, 3}}));
    check(w.setLocal(joint, w.local(model)));
    auto initial = w.matrix(model);
    check(w.reparent(joint, model) && w.reparent(model, root));
    check(near(w.matrix(model), initial) && near(w.matrix(joint), initial));
    check(!w.reparent(root, joint) && !w.reparent(joint, joint) && !w.reparent(model, stale));
    check(w.setPosition(root, {3, 5, -4}));
    check(near(w.matrix(joint), glm::translate(glm::mat4(1), V(1, 0, 0)) * initial));
    auto previous = w.matrix(joint);
    check(w.reparent(model, other) && near(previous, w.matrix(joint)));
    check(w.reparent(model, root) && near(previous, w.matrix(joint)));
    check(w.reparent(model, {}) && near(previous, w.matrix(joint)));
    check(w.reparent(model, root));
    auto invalid = w.local(model);
    invalid.scale.y = 0;
    check(!w.setLocal(model, invalid) && near(previous, w.matrix(joint)));
    invalid = w.local(model);
    invalid.position.x = std::numeric_limits<float>::infinity();
    check(!w.setLocal(model, invalid));
    check(w.setLocal(other, {{}, glm::quat(V(0, .3f, 0)), V(3, 2, 1)}));
    check(!w.reparent(model, other) && w.parent(model) == root && near(previous, w.matrix(joint)));
    w.info(root).visible = false;
    w.update();
    check(!w.visible(joint) && w.active(joint));
    w.info(root).active = false;
    w.update();
    check(!w.active(model));
    w.info(root).visible = w.info(root).active = true;
    w.update();
    auto copy = w.duplicate(model);
    check(w.model(copy) == w.model(model) && w.id(copy) != w.id(model) && w.parent(copy) == root);
    Entity child;
    for (auto e : w.entities())
        if (w.parent(e) == copy)
            child = e;
    check(w.valid(child) && w.id(child) != w.id(joint) && w.light(child).has_value());
    check(w.setPosition(copy, {4, 5, 6}) && near(previous, w.matrix(joint)));
    w.erase(copy);
    check(!w.valid(child) && !w.valid(copy) && w.valid(joint));
    auto saved = save(w);
    World loaded;
    std::istringstream input(saved);
    check(readScene(input, loaded));
    auto obj = loaded.find(w.id(model));
    check(!loaded.valid(model) && loaded.info(obj).name == w.info(model).name &&
          loaded.info(obj).layer == 12);
    check(loaded.info(obj).tag == w.info(model).tag && loaded.model(obj) == w.model(model));
    check(loaded.camera(loaded.parent(obj))->fov == 65 && near(loaded.matrix(obj), w.matrix(model)));
    auto maxId = w.id(other);
    check(loaded.id(loaded.create("New")) > maxId);
    auto unchanged = save(loaded);
    for (auto bad :
         {saved + "junk", saved.substr(0, saved.size() / 2), std::string("VKGALLERY 3 999999999 3")}) {
        std::istringstream invalidInput(bad);
        check(!readScene(invalidInput, loaded) && save(loaded) == unchanged);
    }
    auto row = saved.find('\n') + 1;
    auto end = saved.find('\n', row);
    auto first = saved.substr(row, end - row + 1);
    auto second = saved.substr(end + 1, saved.find('\n', end + 1) - end);
    auto reversed = saved.substr(0, row) + second + first + saved.substr(end + 1 + second.size());
    std::istringstream reversedInput(reversed);
    check(readScene(reversedInput, loaded) && near(loaded.matrix(loaded.find(w.id(joint))), previous));
    for (auto parent : {w.id(model), uint64_t(9999)}) {
        auto bad = saved;
        bad.replace(bad.find(" 0 ", row) + 1, 1, std::to_string(parent));
        std::istringstream invalidInput(bad);
        check(!readScene(invalidInput, loaded));
    }
    auto duplicate = saved;
    duplicate.replace(end + 1, 1, std::to_string(w.id(root)));
    std::istringstream dupInput(duplicate);
    check(!readScene(dupInput, loaded));
    w.erase(root);
    check(w.entities().size() == 1 && w.valid(other));
    for (int i = 0; i < 5000; i++)
        w.create("Box", {"box"}, Body::Dynamic);
    check(w.entities().size() == 5001);
    legacy();
    if (argc == 2) {
        std::ifstream in(argv[1]);
        check(readGallery(in, example(), loaded));
        auto migrated = save(loaded);
        std::istringstream data(migrated);
        World restored;
        check(readScene(data, restored) && restored.entities().size() == loaded.entities().size());
        std::cout << "Migrated " << argv[1] << " in memory\n";
    }
}
