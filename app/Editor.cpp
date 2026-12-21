#include "Editor.h"
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <chrono>
#include <stdexcept>

namespace vkeng {
namespace {
using V = glm::vec3;
constexpr char sceneFile[] = "gallery.vks";
} // namespace
Editor::Editor(Engine &e, Gallery &source, bool empty)
    : engine(e), cam(e.camera()), home(cam), gallery(source), world(empty ? World{} : source.world),
      prototypes(source.prototypes) {
    treeOpen = empty;
    // The empty project only needs two primitive prototypes.
    for (bool sphere : {false, true}) {
        std::vector<Vertex> v;
        std::vector<uint32_t> idx;
        if (sphere)
            Mesh::makeSphere(v, idx, .5f, 48, 32);
        else
            Mesh::makeCube(v, idx, 1);
        for (auto &p : v)
            p.pos.y += .5f;
        auto m = e.addMesh(v, idx, e.defaultTexture());
        if (!m)
            throw std::runtime_error("Primitive allocation failed");
        m->setColor(sphere ? glm::vec4(.16f, .56f, 1, 1) : glm::vec4(1, .34f, .09f, 1));
        m->setVisible(false);
        prototypes.emplace(sphere ? "sphere" : "box", m);
    }
    sync();
}
namespace {
// SDL can complete a native dialog on a different thread after the editor closes.
std::mutex dialogLock;
std::string dialogPath;
void SDLCALL chosen(void *, const char *const *files, int) {
    std::lock_guard lock(dialogLock);
    if (files && files[0])
        dialogPath = files[0];
    if (!files)
        SDL_Log("File dialog failed: %s", SDL_GetError());
}
} // namespace
void Editor::showImportDialog() {
    if (!window || play || pending.valid())
        return;
    static constexpr SDL_DialogFileFilter filter{"Blender / glTF Binary", "blend;glb"};
    SDL_ShowOpenFileDialog(chosen, nullptr, window, &filter, 1, nullptr, false);
}
void Editor::registerModel(ImportedModel model, std::string name) {
    if (assets.contains(model.id))
        return;
    auto &geo = model.geometry;
    auto lo = geo.vertices.front().pos, hi = lo;
    for (auto &v : geo.vertices) {
        lo = glm::min(lo, v.pos);
        hi = glm::max(hi, v.pos);
    }
    auto size = hi - lo;
    if (!(glm::length(size) > 1e-6f))
        throw std::runtime_error("Empty model bounds");
    // Use a bottom-centre pivot without changing the model's dimensions.
    auto pivot = (lo + hi) * .5f;
    pivot.y = lo.y;
    for (auto &v : geo.vertices)
        v.pos -= pivot;
    auto *prototype = engine.addModel(geo);
    prototype->setMaterial(32.f, .10f);
    prototype->setVisible(false);
    assets.emplace(model.id, Asset{prototype, std::move(name)});
}
void Editor::place(uint64_t id) {
    checkpoint();
    auto size = assets.at(id).prototype->bounds();
    auto d = size.hi - size.lo;
    float yaw = d.z > d.x ? 90.f : 0.f;
    float scale = glm::clamp(1.5f / std::max({d.x, d.y, d.z}), .05f, 1.f);
    // Pick a free spot for each new instance, starting at the front of the stage.
    V location(0, 1.1f, 2.1f);
    auto occupied = [&](Entity e) {
        return world.model(e).snapshot && glm::distance(location, V(world.matrix(e)[3])) < .01f;
    };
    while (std::any_of(world.entities().begin(), world.entities().end(), occupied)) {
        location.x += .6f;
        if (location.x > 3.f) {
            location.x = -3.f;
            location.y += .4f;
        }
    }
    selected = world.create(assets.at(id).name, {"import", id}, Body::Static);
    world.info(selected).layer = std::max(filter, 0);
    world.setLocal(selected, {location, glm::angleAxis(glm::radians(yaw), V(0, 1, 0)), V(scale)});
    sync();
    auto b = size.transformed(world.matrix(selected));
    cam = Camera((b.lo + b.hi) * .5f, std::max(.15f, glm::length(b.hi - b.lo) * 1.15f), 78, 12, 40, .005f);
    message("IMPORTED   /   Home: gallery");
}
void Editor::importNow(const std::string &path) {
    auto model = importFile(path);
    auto id = model.id;
    registerModel(std::move(model), std::filesystem::path(path).filename().string());
    place(id);
}
void Editor::startImport(std::string path) {
    if (play || pending.valid()) {
        message("Finish playing or importing first");
        return;
    }
    pendingName = std::filesystem::path(path).filename().string();
    pending = std::async(std::launch::async, importFile, std::filesystem::path(path));
}
void Editor::pollImport() {
    std::string path;
    {
        std::lock_guard lock(dialogLock);
        path.swap(dialogPath);
    }
    if (!path.empty())
        startImport(path);
    if (play || !pending.valid() || pending.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        return;
    try {
        auto model = pending.get();
        auto id = model.id;
        registerModel(std::move(model), pendingName);
        place(id);
    } catch (const std::exception &e) {
        SDL_Log("Import failed: %s", e.what());
        message(e.what());
        noticeTime = 6;
    }
}

void Editor::message(std::string s) {
    notice = std::move(s);
    noticeTime = 2;
}
Mesh *Editor::prototype(Entity e) const {
    const auto &m = world.model(e);
    if (m.snapshot)
        return assets.at(m.snapshot).prototype;
    return m.key.empty() ? nullptr : prototypes.at(m.key);
}
bool Editor::shown(Entity e) const {
    return world.visible(e) && (filter < 0 || filter == world.info(e).layer);
}
void Editor::sync() {
    world.update();
    size_t used = 0;
    Entity sun;
    for (auto e : world.entities()) {
        if (!shown(e))
            continue;
        // A single directional light is supported. A hierarchy edit must not change its priority.
        if (world.light(e) && (!sun || world.id(e) < world.id(sun)))
            sun = e;
        auto *src = prototype(e);
        if (!src)
            continue;
        if (used == draws.size())
            draws.push_back({engine.instance(*src), src});
        auto &draw = draws[used++];
        if (draw.source != src) {
            *draw.mesh = *src;
            draw.source = src;
        }
        draw.mesh->setVisible(true);
        draw.mesh->setModel(world.matrix(e));
    }
    if (sun) {
        const auto &light = *world.light(sun);
        engine.setLight(glm::mat3(world.matrix(sun)) * light.direction, light.color, light.ambient);
    } else
        engine.setLight({0, 1, 0}, {0, 0, 0}, {.65f, .65f, .65f});
    for (size_t i = used; i < draws.size(); ++i)
        draws[i].mesh->setVisible(false);
    if (!world.valid(selected))
        selected = {};
}
void Editor::checkpoint() { remember(world); }
void Editor::remember(World old) {
    if (undo.size() == 64)
        undo.erase(undo.begin());
    undo.push_back(std::move(old));
    redo.clear();
}
void Editor::restore(std::vector<World> &from, std::vector<World> &to) {
    if (from.empty())
        return;
    auto id = selected ? world.id(selected) : 0;
    to.push_back(std::move(world));
    world = std::move(from.back());
    from.pop_back();
    world.renewHandles();
    selected = world.find(id);
    sync();
}
void Editor::ensureGallery() {
    if (!gallery.world.entities().empty())
        return;
    auto before = cam;
    gallery = buildDemoScene(engine, gallery.photoPath, gallery.modelPath);
    cam = before;
    prototypes.insert(gallery.prototypes.begin(), gallery.prototypes.end());
}
bool Editor::load(std::istream &in) {
    if (pending.valid())
        return false;
    if (gallery.world.entities().empty()) {
        std::string magic;
        int version;
        if (!(in >> magic >> version) || magic != "VKGALLERY")
            return false;
        in.seekg(0);
        if (version == 1 || version == 2)
            ensureGallery();
    }
    World next;
    if (!readGallery(in, gallery.world, next))
        return false;
    for (Entity e : next.entities()) {
        const auto &m = next.model(e);
        if (m.snapshot) {
            if (m.key != "import")
                return false;
            if (!assets.contains(m.snapshot))
                registerModel({m.snapshot, readSnapshot(m.snapshot)}, next.info(e).name);
        } else if (!m.key.empty() && !prototypes.contains(m.key)) {
            ensureGallery();
            if (!prototypes.contains(m.key))
                return false;
        }
    }
    checkpoint();
    world = std::move(next);
    selected = {};
    filter = -1;
    sync();
    return true;
}
void Editor::capture(bool enabled) {
    left = pan = dragged = false;
    if (!window)
        return;
    if (!SDL_SetWindowRelativeMouseMode(window, enabled))
        message(SDL_GetError());
    SDL_GetMouseState(&mouse.x, &mouse.y);
}
void Editor::colliders() {
    solids.clear();
    moving.clear();
    for (Entity e : world.entities()) {
        Body body = world.physics(e).body;
        if (!world.active(e) || body == Body::None)
            continue;
        auto *src = prototype(e);
        if (!src)
            continue;
        auto it = gallery.colliders.find(world.model(e).key);
        if (it != gallery.colliders.end()) {
            for (auto &box : it->second)
                solids.push_back(box.transformed(world.matrix(e)));
        } else {
            // Parented bodies follow the parent instead of integrating gravity twice.
            if (!world.parent(e) && (body == Body::Dynamic || body == Body::Bouncy))
                moving.push_back({e, solids.size()});
            solids.push_back(src->bounds().transformed(world.matrix(e)));
        }
    }
}
void Editor::togglePlay() {
    if (play) {
        play = false;
        world = std::move(savedEdit);
        cam = previous;
        filter = savedFilter;
        sync();
        capture(false);
        return;
    }
    colliders();
    player = {};
    for (auto &b : solids)
        if (player.body().overlaps(b)) {
            message("SPAWN BLOCKED");
            return;
        }
    savedEdit = world;
    previous = cam;
    savedFilter = filter;
    filter = -1;
    cam = Camera({0, 1.58f, 2.8f}, 1, 90, 0, 67, .035f);
    fly = jump = false;
    play = true;
    accumulator = 0;
    sync();
    capture(true);
}
void Editor::push() {
    auto e = pick(cam.forward());
    if (!e || std::none_of(moving.begin(), moving.end(), [&](auto &b) { return b.entity == e; })) {
        message("AIM AT A DYNAMIC BODY");
        return;
    }
    auto b = prototype(e)->bounds().transformed(world.matrix(e));
    float t = b.hit(cam.eyePosition(), cam.forward());
    if (t < 0 || t > 3.5f) {
        message("MOVE CLOSER");
        return;
    }
    world.physics(e).velocity = cam.forward() * 4.f + V(0, 2.4f, 0);
}
void Editor::simulate() {
    for (auto [e, index] : moving) {
        auto &box = solids[index];
        auto &physics = world.physics(e);
        auto &v = physics.velocity;
        v.y -= 13.f * Player::step;
        V position = world.local(e).position;
        // Substitute the player's body for this object's own collider during the sweep.
        auto body = box;
        box = player.body();
        for (int axis : {0, 2, 1}) {
            float requested = v[axis] * Player::step;
            float moved = sweepAxis(body, axis, requested, solids);
            if (axis == 1)
                moved = std::max(moved, -body.lo.y);
            else {
                float low = axis == 0 ? -7.f : -5.85f;
                if (body.lo[axis] >= low && body.hi[axis] <= 7.f)
                    moved = glm::clamp(moved, low - body.lo[axis], 7.f - body.hi[axis]);
            }
            position[axis] += moved;
            body.lo[axis] += moved;
            body.hi[axis] += moved;
            if (moved != requested) {
                v[axis] = physics.body == Body::Bouncy && std::abs(v[axis]) > .45f ? -.52f * v[axis] : 0;
                if (axis == 1) {
                    v.x *= .95f;
                    v.z *= .95f;
                }
            }
        }
        box = body;
        world.setPosition(e, position);
    }
    if (!moving.empty())
        colliders();
}
void Editor::spawn(bool sphere) {
    checkpoint();
    auto p = cam.eyePosition() + cam.forward() * 2.5f;
    p.y = std::max(0.f, p.y - .325f);
    selected = sphere ? world.create("Sphere", {"sphere"}, Body::Bouncy)
                      : world.create("Box", {"box"}, Body::Dynamic);
    world.info(selected).layer = std::max(filter, 0);
    world.setLocal(selected, {p, {1, 0, 0, 0}, V(.65f)});
    sync();
}
Entity Editor::pick(V dir) const {
    float nearest = 1e6f;
    Entity result;
    for (auto e : world.entities()) {
        if (!shown(e))
            continue;
        auto *src = prototype(e);
        if (!src || gallery.colliders.contains(world.model(e).key))
            continue;
        auto inv = glm::inverse(world.matrix(e));
        float t = src->bounds().hit(inv * glm::vec4(cam.eyePosition(), 1), inv * glm::vec4(dir, 0));
        if (t >= 0 && t < nearest) {
            result = e;
            nearest = t;
        }
    }
    return result;
}
V Editor::mouseRay() const {
    int w, h;
    SDL_GetWindowSize(window, &w, &h);
    if (w <= 0 || h <= 0)
        return cam.forward();
    return cam.ray(2 * mouse.x / w - 1, 2 * mouse.y / h - 1, float(w) / h);
}
void Editor::button(int b, int action, int mods) {
    if (play)
        return;
    bool down = action == 1;
    if (b == SDL_BUTTON_RIGHT) {
        fly = down;
        capture(fly);
        return;
    }
    if (fly)
        return;
    if (b == SDL_BUTTON_MIDDLE) {
        pan = down;
        return;
    }
    if (b != SDL_BUTTON_LEFT)
        return;
    if (down) {
        left = true;
        start = mouse;
        dragged = false;
        if (mods & SDL_KMOD_SHIFT) {
            selected = pick(mouseRay());
            if (selected) {
                auto p = V(world.matrix(selected)[3]);
                auto ray = mouseRay();
                if (std::abs(ray.y) > .001f) {
                    float t = (p.y - cam.eyePosition().y) / ray.y;
                    if (t > 0) {
                        grab = p - (cam.eyePosition() + ray * t);
                        checkpoint();
                        dragged = true;
                    }
                }
            }
        }
    } else {
        if (left && !dragged && glm::length(mouse - start) < 3)
            selected = pick(mouseRay());
        left = dragged = false;
    }
}
void Editor::cursor(glm::vec2 pos) {
    auto d = pos - mouse;
    mouse = pos;
    if (pan)
        cam.move((-cam.right() * d.x + glm::cross(cam.right(), cam.forward()) * d.y) * cam.distance() *
                 .0012f);
    else if (left && dragged && selected) {
        auto p = V(world.matrix(selected)[3]);
        auto ray = mouseRay();
        if (std::abs(ray.y) < .001f)
            return;
        float t = (p.y - cam.eyePosition().y) / ray.y;
        if (t > 0)
            world.setPosition(selected, cam.eyePosition() + t * ray + grab);
        sync();
    } else if (left)
        cam.orbit(d.x * .25f, d.y * .25f);
}
void Editor::key(int k, int mods) {
    bool ctrl = mods & SDL_KMOD_CTRL;
    if (k == SDL_SCANCODE_F1) {
        help = !help;
        hud = true;
        return;
    }
    if (k == SDL_SCANCODE_H) {
        hud = !hud;
        help = false;
        return;
    }
    if (k == SDL_SCANCODE_ESCAPE) {
        if (help)
            help = false;
        else if (play)
            togglePlay();
        else if (fly) {
            fly = false;
            capture(false);
        } else if (window)
            quitting = true;
        return;
    }
    if (k == SDL_SCANCODE_TAB) {
        togglePlay();
        return;
    }
    if (play) {
        if (k == SDL_SCANCODE_SPACE)
            jump = true;
        if (k == SDL_SCANCODE_E)
            push();
        return;
    }
    if (dragged)
        return;
    if (ctrl && k == SDL_SCANCODE_I) {
        showImportDialog();
        return;
    }
    if (ctrl && k == SDL_SCANCODE_Z) {
        restore(undo, redo);
        return;
    }
    if (ctrl && k == SDL_SCANCODE_Y) {
        restore(redo, undo);
        return;
    }
    if (pending.valid() && (k == SDL_SCANCODE_F5 || k == SDL_SCANCODE_F9)) {
        message("Wait for import");
        return;
    }
    if (k == SDL_SCANCODE_F5) {
        constexpr char temp[] = "gallery.vks.tmp";
        std::ofstream out(temp);
        writeScene(out, world);
        out.close();
        std::error_code error;
        if (out)
            std::filesystem::rename(temp, sceneFile, error);
        message(out && !error ? "SCENE SAVED" : "SAVE FAILED");
        return;
    }
    if (k == SDL_SCANCODE_F9) {
        std::ifstream in(sceneFile);
        try {
            message(load(in) ? "SCENE LOADED" : "LOAD FAILED");
        } catch (const std::exception &e) {
            message(e.what());
            SDL_Log("%s", e.what());
        }
        return;
    }
    if (k == SDL_SCANCODE_HOME) {
        cam = home;
        selected = {};
        return;
    }
    if (k == SDL_SCANCODE_BACKSPACE || (ctrl && k == SDL_SCANCODE_N)) {
        if (pending.valid()) {
            message("Wait for import");
            return;
        }
        if (k == SDL_SCANCODE_BACKSPACE) {
            try {
                ensureGallery();
            } catch (const std::exception &ex) {
                message(ex.what());
                return;
            }
        }
        checkpoint();
        world = k == SDL_SCANCODE_BACKSPACE ? gallery.world : World{};
        world.renewHandles();
        selected = {};
        filter = -1;
        cam = home;
        sync();
        return;
    }
    if (k == SDL_SCANCODE_B || k == SDL_SCANCODE_N) {
        spawn(k == SDL_SCANCODE_N);
        return;
    }
    if (k >= SDL_SCANCODE_1 && k <= SDL_SCANCODE_9) {
        size_t n = k - SDL_SCANCODE_1;
        if (n < gallery.shortcuts.size()) {
            auto e = world.find(gallery.shortcuts[n]);
            if (e && world.model(e) == gallery.world.model(gallery.world.find(gallery.shortcuts[n])))
                selected = e;
        }
        return;
    }
    if (!selected)
        return;
    const auto &matrix = world.matrix(selected);
    auto src = prototype(selected);
    auto b = src ? src->bounds().transformed(matrix) : Bounds{V(matrix[3]) - .25f, V(matrix[3]) + .25f};
    if (k == SDL_SCANCODE_F) {
        cam = Camera((b.lo + b.hi) * .5f, std::max(.1f, glm::length(b.hi - b.lo) * 1.25f), cam.yaw(),
                     cam.pitch(), 46, .005f);
        return;
    }
    if (ctrl && k == SDL_SCANCODE_D) {
        checkpoint();
        selected = world.duplicate(selected);
        world.setPosition(selected, V(world.matrix(selected)[3]) + V(.25f, 0, 0));
        sync();
        return;
    }
    if (k == SDL_SCANCODE_DELETE) {
        checkpoint();
        world.erase(selected);
        selected = {};
        sync();
        return;
    }
    auto t = world.local(selected);
    float step = (mods & SDL_KMOD_SHIFT) ? .25f : .05f;
    switch (k) {
    case SDL_SCANCODE_LEFT:
        t.position.x -= step;
        break;
    case SDL_SCANCODE_RIGHT:
        t.position.x += step;
        break;
    case SDL_SCANCODE_UP:
        t.position.z -= step;
        break;
    case SDL_SCANCODE_DOWN:
        t.position.z += step;
        break;
    case SDL_SCANCODE_PAGEUP:
        t.position.y += step;
        break;
    case SDL_SCANCODE_PAGEDOWN:
        t.position.y -= step;
        break;
    case SDL_SCANCODE_R:
        t.rotation =
            glm::angleAxis(glm::radians(mods & SDL_KMOD_SHIFT ? -15.f : 15.f), V(0, 1, 0)) * t.rotation;
        break;
    case SDL_SCANCODE_EQUALS:
        t.scale *= 1.1f;
        break;
    case SDL_SCANCODE_MINUS:
        t.scale /= 1.1f;
        break;
    case SDL_SCANCODE_G:
        checkpoint();
        world.setPosition(selected, V(matrix[3]) - V(0, src ? b.lo.y : matrix[3].y, 0));
        sync();
        return;
    default:
        return;
    }
    checkpoint();
    if (!world.setLocal(selected, t))
        message("Invalid transform");
    sync();
}
void Editor::event(const SDL_Event &ev) {
    if (window && ImGui::GetCurrentContext())
        ImGui_ImplSDL3_ProcessEvent(&ev);
    const bool mouseUI = ImGui::GetCurrentContext() && ImGui::GetIO().WantCaptureMouse && !fly && !play;
    switch (ev.type) {
    case SDL_EVENT_DROP_FILE:
        if (ev.drop.data)
            startImport(ev.drop.data);
        break;
    case SDL_EVENT_QUIT:
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
        quitting = true;
        break;
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        engine.resize();
        break;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        if (play)
            togglePlay();
        fly = false;
        capture(false);
        break;
    case SDL_EVENT_KEY_DOWN: {
        if (ImGui::GetCurrentContext() && ImGui::GetIO().WantTextInput)
            break;
        auto k = ev.key.scancode;
        bool repeat = (k >= SDL_SCANCODE_RIGHT && k <= SDL_SCANCODE_UP) || k == SDL_SCANCODE_PAGEUP ||
                      k == SDL_SCANCODE_PAGEDOWN || k == SDL_SCANCODE_MINUS || k == SDL_SCANCODE_EQUALS ||
                      k == SDL_SCANCODE_R;
        if (!ev.key.repeat || repeat)
            key(k, ev.key.mod);
        break;
    }
    case SDL_EVENT_MOUSE_MOTION:
        if (fly || play)
            cam.look(.135f * ev.motion.xrel, .135f * ev.motion.yrel);
        else if (!mouseUI || left || pan)
            cursor({ev.motion.x, ev.motion.y});
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
        if (!mouseUI || ev.type == SDL_EVENT_MOUSE_BUTTON_UP) {
            mouse = {ev.button.x, ev.button.y};
            button(ev.button.button, ev.button.down, SDL_GetModState());
        }
        break;
    case SDL_EVENT_MOUSE_WHEEL:
        if (!mouseUI) {
            float delta = ev.wheel.y * (ev.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -1.f : 1.f);
            if (fly)
                speed = glm::clamp(speed * std::pow(1.2f, delta), .15f, 32.f);
            else if (!play)
                cam.zoom(delta * .1f);
        }
        break;
    }
}
void Editor::update(float dt) {
    pollImport();
    dt = glm::clamp(dt, 0.f, .1f);
    engine.beginUI(dt);
    auto down = [&](int k) {
        return window && !ImGui::GetIO().WantTextInput && SDL_GetKeyboardState(nullptr)[k];
    };
    auto forward = cam.forward();
    if (play)
        forward = glm::normalize(V(forward.x, 0, forward.z));
    V dir = forward * float(down(SDL_SCANCODE_W) - down(SDL_SCANCODE_S)) +
            cam.right() * float(down(SDL_SCANCODE_D) - down(SDL_SCANCODE_A));
    if (!play)
        dir.y += down(SDL_SCANCODE_E) - down(SDL_SCANCODE_Q);
    dir /= std::max(1.f, glm::length(dir));
    bool sprint = down(SDL_SCANCODE_LSHIFT) || down(SDL_SCANCODE_RSHIFT);
    if (play) {
        accumulator += dt;
        while (accumulator >= Player::step) {
            simulate();
            player.tick(dir * (sprint ? 5.f : 2.55f), jump, solids);
            accumulator -= Player::step;
            jump = false;
        }
        if (!moving.empty())
            sync();
        cam.move(player.feet + V(0, 1.58f, 0) - cam.eyePosition());
    } else if (!down(SDL_SCANCODE_LCTRL) && !down(SDL_SCANCODE_RCTRL))
        cam.move(dir * (speed * dt * (sprint ? 3 : 1)));
    elapsed += dt;
    frames++;
    noticeTime -= dt;
    if (elapsed >= .4f) {
        fps = int(frames / elapsed + .5f);
        elapsed = 0;
        frames = 0;
    }
    overlay();
    ImGui::Render();
}
} // namespace vkeng
