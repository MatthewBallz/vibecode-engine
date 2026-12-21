#include "Editor.h"
#include <sstream>
#include <stdexcept>

namespace vkeng {
using V = glm::vec3;
namespace {
void require(bool ok) {
    if (!ok)
        throw std::runtime_error("Editor self-check failed");
}
std::string snapshot(const World &world) {
    std::ostringstream s;
    writeScene(s, world);
    return s.str();
}
} // namespace
void Editor::checkImport(const std::string &path) {
    auto before = snapshot(world);
    SDL_Event drop{};
    drop.type = SDL_EVENT_DROP_FILE;
    drop.drop.data = path.c_str();
    event(drop);
    require(pending.valid());
    pending.wait();
    pollImport();
    require(selected && world.model(selected).snapshot);
    auto id = world.id(selected);
    auto after = snapshot(world);
    require(!readSnapshot(world.model(selected).snapshot).indices.empty());
    restore(undo, redo);
    require(snapshot(world) == before);
    restore(redo, undo);
    require(snapshot(world) == after);
    std::istringstream input(after);
    require(load(input));
    selected = world.find(id);
    require(selected && world.model(selected).snapshot);
    help = false;
    SDL_Log("Drop, snapshot, undo and redo OK");
}
void Editor::selfCheck() {
    cam = Camera({0, 1.18f, 0}, 4.24f, 90.f, 3.5f, 44.f);
    auto original = snapshot(world);
    const bool startedEmpty = world.entities().empty();
    key(SDL_SCANCODE_N, SDL_KMOD_CTRL);
    require(world.entities().empty());
    spawn(false);
    require(pick(cam.forward()) == selected);
    auto box = selected;
    key(SDL_SCANCODE_RIGHT, 0);
    auto moved = snapshot(world);
    restore(undo, redo);
    require(snapshot(world) != moved);
    restore(redo, undo);
    require(snapshot(world) == moved && !world.valid(box));
    selected = world.entities().front();
    key(SDL_SCANCODE_D, SDL_KMOD_CTRL);
    require(world.entities().size() == 2);
    key(SDL_SCANCODE_DELETE, 0);
    require(world.entities().size() == 1 && !selected);
    key(SDL_SCANCODE_N, SDL_KMOD_CTRL);
    spawn(true);
    auto ball = selected;
    auto start = world.local(ball).position;
    key(SDL_SCANCODE_TAB, 0);
    require(play);
    key(SDL_SCANCODE_SPACE, 0);
    update(.05f);
    require(player.feet.y > 0 && world.local(ball).position.y < start.y);
    auto aim = world.local(ball).position + V(0, .325f, 0) - cam.eyePosition();
    cam.look(0, glm::degrees(std::atan2(-aim.y, -aim.z)));
    key(SDL_SCANCODE_E, 0);
    require(world.physics(ball).velocity.z < -1);
    engine.render();
    key(SDL_SCANCODE_TAB, 0);
    require(!play && world.local(ball).position == start);
    if (startedEmpty) {
        key(SDL_SCANCODE_BACKSPACE, 0);
        require(!world.entities().empty());
        update(.016f);
        engine.render();
    }
    std::istringstream input(original);
    require(load(input));
    auto saved = snapshot(world);
    std::istringstream bad("VKGALLERY 3 2 3\n");
    require(!load(bad) && saved == snapshot(world));
    cam = home;
    key(SDL_SCANCODE_3, 0);
    treeOpen = true;
    update(.016f);
}
} // namespace vkeng
