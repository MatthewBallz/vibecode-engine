#include "Editor.h"
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <cstdio>
#include <mutex>
#include <chrono>
#include <stdexcept>

namespace vkeng {
namespace {
using V = glm::vec3;
constexpr int legacySlots = 12;
constexpr size_t maxItems = figureCount + 2048;
constexpr char sceneFile[] = "gallery.vks";
// Older galleries stored the primitive slots immediately after the first four figures.
bool readGallery(std::istream &in, Layout &next) {
    std::string magic;
    int version;
    size_t count;
    if (!(in >> magic >> version >> count) || magic != "VKGALLERY" || (version != 1 && version != 2))
        return false;
    if (count != 4 + legacySlots) {
        if (count < figureCount + legacySlots || count > maxItems || count % 2)
            return false;
        Layout loaded(count);
        in.seekg(0);
        if (!readLayout(in, loaded))
            return false;
        for (int i = 0; i < figureCount; ++i)
            if (loaded[i].asset)
                return false;
        next.swap(loaded);
        return true;
    }
    if (version != 1)
        return false;
    in.clear();
    in.seekg(0);
    Layout legacy(4 + legacySlots);
    if (!readLayout(in, legacy))
        return false;
    for (int i : {2, 3}) {
        V oldCenter(i == 2 ? 1.83f : -1.83f, .42f, -.41f);
        if (glm::distance(legacy[i].position, oldCenter) < .0001f)
            legacy[i].position = next[i].position;
    }
    std::copy_n(legacy.begin(), 4, next.begin());
    std::copy(legacy.begin() + 4, legacy.end(), next.begin() + figureCount);
    return true;
}
} // namespace
Editor::Editor(Engine &e, const GalleryActors &actors)
    : engine(e), cam(e.camera()), home(cam), meshes(actors.begin(), actors.end()),
      names{"COBALT", "EMBER", "ORBIT", "MATCHPOINT", "FRONT LEFT", "RELAY"} {
    for (auto m : meshes) {
        auto mat = m->model();
        layout.push_back(
            {V(mat[3]), glm::degrees(std::atan2(mat[2].x, mat[2].z)), glm::length(V(mat[0])), true});
    }
    // Immutable prototypes back the reusable editor slots.
    for (int i = 0; i < 2; i++) {
        std::vector<Vertex> v;
        std::vector<uint32_t> idx;
        if (i % 2)
            Mesh::makeSphere(v, idx, .5f, 48, 32);
        else
            Mesh::makeCube(v, idx, 1);
        for (auto &p : v)
            p.pos.y += .5f;
        auto m = e.addMesh(v, idx, e.defaultTexture());
        if (!m)
            throw std::runtime_error("Primitive allocation failed");
        m->setColor(i % 2 ? glm::vec4(.16f, .56f, 1, 1) : glm::vec4(1, .34f, .09f, 1));
        m->setVisible(false);
        primitives[i] = m;
        meshes.push_back(e.instance(*m));
        names.push_back((i % 2 ? "SPHERE " : "BOX ") + std::to_string(1 + i / 2));
    }
    layout.resize(figureCount + legacySlots, Pose{{}, 0, .65f, false});
    bound.resize(meshes.size());
    initial = layout;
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
    size_t i = figureCount;
    while (i < layout.size() && layout[i].visible)
        ++i;
    if (i >= maxItems)
        throw std::runtime_error("Object limit reached");
    checkpoint();
    if (i == layout.size())
        layout.resize(i + 2, Pose{{}, 0, .65f, false});
    auto size = assets.at(id).prototype->bounds();
    auto d = size.hi - size.lo;
    float yaw = d.z > d.x ? 90.f : 0.f;
    float scale = glm::clamp(1.5f / std::max({d.x, d.y, d.z}), .05f, 1.f);
    // Pick a free spot for each new instance, starting at the front of the stage.
    V location(0, 1.1f, 2.1f);
    auto occupied = [&](const Pose &p) {
        return p.visible && p.asset && glm::distance(location, p.position) < .01f;
    };
    while (std::any_of(layout.begin(), layout.end(), occupied)) {
        location.x += .6f;
        if (location.x > 3.f) {
            location.x = -3.f;
            location.y += .4f;
        }
    }
    layout[i] = {location, yaw, scale, true, id};
    selected = int(i);
    sync();
    auto b = size.transformed(layout[i].matrix());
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
void Editor::sync() {
    while (meshes.size() < layout.size()) {
        size_t slot = meshes.size() - figureCount;
        meshes.push_back(engine.instance(*primitives[slot % 2]));
        bound.push_back(0);
        names.push_back((slot % 2 ? "SPHERE " : "BOX ") + std::to_string(1 + slot / 2));
    }
    for (size_t i = layout.size(); i < meshes.size(); ++i)
        meshes[i]->setVisible(false);
    for (size_t i = 0; i < layout.size(); i++) {
        auto m = meshes[i];
        if (bound[i] != layout[i].asset) {
            auto id = layout[i].asset;
            size_t slot = i - figureCount;
            *m = id ? *assets.at(id).prototype : *primitives[slot % 2];
            names[i] =
                id ? assets.at(id).name : ((slot % 2 ? "SPHERE " : "BOX ") + std::to_string(1 + slot / 2));
            bound[i] = id;
        }
        m->setVisible(layout[i].visible);
        m->setModel(layout[i].matrix());
    }
    if (selected >= 0 && (size_t(selected) >= layout.size() || !layout[selected].visible))
        selected = -1;
}
void Editor::checkpoint() {
    if (undo.size() == 64)
        undo.erase(undo.begin());
    undo.push_back(layout);
    redo.clear();
}
void Editor::restore(std::vector<Layout> &from, std::vector<Layout> &to) {
    if (from.empty())
        return;
    to.push_back(layout);
    layout = std::move(from.back());
    from.pop_back();
    sync();
}
void Editor::capture(bool enabled) {
    left = pan = dragged = false;
    if (!window)
        return;
    if (!SDL_SetWindowRelativeMouseMode(window, enabled))
        message(SDL_GetError());
    SDL_GetMouseState(&mouse.x, &mouse.y);
}
void Editor::togglePlay() {
    if (play) {
        play = false;
        layout = savedEdit;
        sync();
        cam = previous;
        capture(false);
        return;
    }
    solids = {{{-.84f, 0, -.84f}, {.84f, .12f, .84f}}, {{-2.87f, 0, -.9f}, {-1.89f, .42f, .08f}},
              {{1.89f, 0, -.9f}, {2.87f, .42f, .08f}}, {{-1.48f, 0, .32f}, {-.80f, .167f, 1.f}},
              {{.80f, 0, .32f}, {1.48f, .167f, 1.f}},  {{1.67f, 1.64f, -1.45f}, {3.16f, 2.53f, -1.29f}}};
    for (size_t i = 0; i < layout.size(); ++i)
        if (layout[i].visible)
            solids.push_back(meshes[i]->bounds().transformed(layout[i].matrix()));
    player = {};
    for (auto b : solids)
        if (player.body().overlaps(b)) {
            message("SPAWN BLOCKED");
            return;
        }
    savedEdit = layout;
    velocity.assign(layout.size(), V(0));
    previous = cam;
    cam = Camera({0, 1.58f, 2.8f}, 1, 90, 0, 67, .035f);
    fly = jump = false;
    play = true;
    accumulator = 0;
    capture(true);
}
void Editor::push() {
    int id = pick(cam.forward());
    if (id < figureCount || layout[id].asset) {
        message("AIM AT A BOX OR SPHERE");
        return;
    }
    auto b = meshes[id]->bounds().transformed(layout[id].matrix());
    float t = b.hit(cam.eyePosition(), cam.forward());
    if (t < 0 || t > 3.5f) {
        message("MOVE CLOSER");
        return;
    }
    velocity[id] = cam.forward() * 4.f + V(0, 2.4f, 0);
}
void Editor::simulate() {
    // The static stage and gallery figures precede the active primitive colliders.
    size_t index =
        solids.size() - std::count_if(layout.begin(), layout.end(), [](auto &item) { return item.visible; });
    for (size_t i = 0; i < layout.size(); i++) {
        auto &p = layout[i];
        if (!p.visible)
            continue;
        auto &box = solids[index++];
        if (i < figureCount || p.asset)
            continue;
        auto &v = velocity[i];
        v.y -= 13.f * Player::step;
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
            p.position[axis] += moved;
            body.lo[axis] += moved;
            body.hi[axis] += moved;
            if (moved != requested) {
                v[axis] = i % 2 && std::abs(v[axis]) > .45f ? -.52f * v[axis] : 0;
                if (axis == 1) {
                    v.x *= .95f;
                    v.z *= .95f;
                }
            }
        }
        box = body;
        meshes[i]->setModel(p.matrix());
    }
}
void Editor::spawn(bool sphere) {
    size_t i = figureCount + int(sphere);
    while (i < layout.size() && layout[i].visible)
        i += 2;
    if (i >= maxItems) {
        message("OBJECT LIMIT REACHED");
        return;
    }
    checkpoint();
    if (i >= layout.size())
        layout.resize(layout.size() + 2, Pose{{}, 0, .65f, false});
    auto p = cam.eyePosition() + cam.forward() * 2.5f;
    p.y = std::max(0.f, p.y - .325f);
    layout[i] = {glm::clamp(p, V(-99), V(99)), 0, .65f, true};
    selected = int(i);
    sync();
}
int Editor::pick(V dir) const {
    float nearest = 1e6f;
    int result = -1;
    for (size_t i = 0; i < layout.size(); i++)
        if (layout[i].visible) {
            auto inv = glm::inverse(layout[i].matrix());
            float t = meshes[i]->bounds().hit(inv * glm::vec4(cam.eyePosition(), 1), inv * glm::vec4(dir, 0));
            if (t >= 0 && t < nearest) {
                result = int(i);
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
            if (selected >= 0) {
                auto p = layout[selected].position;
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
    else if (left && dragged && selected >= 0) {
        auto &p = layout[selected].position;
        auto ray = mouseRay();
        if (std::abs(ray.y) < .001f)
            return;
        float t = (p.y - cam.eyePosition().y) / ray.y;
        if (t > 0)
            p = glm::clamp(cam.eyePosition() + t * ray + grab, V(-100), V(100));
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
    if (k == SDL_SCANCODE_F5) {
        constexpr char temp[] = "gallery.vks.tmp";
        std::ofstream out(temp);
        writeLayout(out, layout);
        out.close();
        std::error_code error;
        if (out)
            std::filesystem::rename(temp, sceneFile, error);
        message(out && !error ? "SCENE SAVED" : "SAVE FAILED");
        return;
    }
    if (k == SDL_SCANCODE_F9) {
        std::ifstream in(sceneFile);
        Layout next = initial;
        if (!readGallery(in, next)) {
            message("LOAD FAILED");
            return;
        }
        try {
            for (auto &pose : next)
                if (pose.asset && !assets.contains(pose.asset))
                    registerModel({pose.asset, readSnapshot(pose.asset)}, "Imported model");
        } catch (const std::exception &e) {
            message(e.what());
            SDL_Log("%s", e.what());
            return;
        }
        checkpoint();
        layout = next;
        sync();
        message("SCENE LOADED");
        return;
    }
    if (k == SDL_SCANCODE_HOME) {
        cam = home;
        selected = -1;
        return;
    }
    if (k == SDL_SCANCODE_BACKSPACE) {
        checkpoint();
        layout = initial;
        sync();
        return;
    }
    if (k == SDL_SCANCODE_B || k == SDL_SCANCODE_N) {
        spawn(k == SDL_SCANCODE_N);
        return;
    }
    if (k >= SDL_SCANCODE_1 && k < SDL_SCANCODE_1 + figureCount) {
        int i = k - SDL_SCANCODE_1;
        selected = layout[i].visible ? i : -1;
        return;
    }
    if (selected < 0)
        return;
    auto &p = layout[selected];
    float step = (mods & SDL_KMOD_SHIFT) ? .25f : .05f;
    if (k == SDL_SCANCODE_F) {
        auto b = meshes[selected]->bounds().transformed(p.matrix());
        cam = Camera((b.lo + b.hi) * .5f, glm::length(b.hi - b.lo) * 1.25f, cam.yaw(), cam.pitch(), 46);
        return;
    }
    auto next = p;
    switch (k) {
    case SDL_SCANCODE_DELETE:
        next.visible = false;
        next.asset = 0;
        break;
    case SDL_SCANCODE_LEFT:
        next.position.x -= step;
        break;
    case SDL_SCANCODE_RIGHT:
        next.position.x += step;
        break;
    case SDL_SCANCODE_UP:
        next.position.z -= step;
        break;
    case SDL_SCANCODE_DOWN:
        next.position.z += step;
        break;
    case SDL_SCANCODE_PAGEUP:
        next.position.y += step;
        break;
    case SDL_SCANCODE_PAGEDOWN:
        next.position.y -= step;
        break;
    case SDL_SCANCODE_R:
        next.yaw = std::remainder(next.yaw + ((mods & SDL_KMOD_SHIFT) ? -15 : 15), 360.f);
        break;
    case SDL_SCANCODE_EQUALS:
        next.scale *= 1.1f;
        break;
    case SDL_SCANCODE_MINUS:
        next.scale /= 1.1f;
        break;
    case SDL_SCANCODE_G:
        next.position.y = -meshes[selected]->bounds().lo.y * p.scale;
        break;
    default:
        return;
    }
    next.position = glm::clamp(next.position, V(-100), V(100));
    next.scale = glm::clamp(next.scale, .05f, 5.f);
    checkpoint();
    p = next;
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
void Editor::overlay() {
    if (!hud)
        return;
    auto &io = ImGui::GetIO();
    int w = int(io.DisplaySize.x), h = int(io.DisplaySize.y);
    if (w < 1 || h < 1)
        return;
    auto &style = ImGui::GetStyle();
    style.FontScaleMain = std::clamp(float(h) / 850.f, 1.f, 2.f);
    style.WindowRounding = 7;
    style.FrameRounding = 4;
    style.WindowBorderSize = 0;
    style.Colors[ImGuiCol_WindowBg] = {.045f, .063f, .105f, .94f};
    style.Colors[ImGuiCol_Button] = {.10f, .25f, .37f, 1};
    auto *out = ImGui::GetBackgroundDrawList();
    const auto cyan = IM_COL32(75, 218, 247, 255);
    ImGui::SetNextWindowPos({12, 12});
    auto flags =
        ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings;
    if (play || fly)
        flags |= ImGuiWindowFlags_NoInputs;
    ImGui::Begin("Gallery", nullptr, flags);
    ImGui::TextColored({.3f, .85f, .97f, 1}, "%s   /   %d FPS   /   F1 Help",
                       play  ? "PLAY"
                       : fly ? "FLY"
                             : "EDIT",
                       fps);
    if (play || fly) {
        out->AddLine({w * .5f - 7, h * .5f}, {w * .5f + 7, h * .5f}, cyan, 2);
        out->AddLine({w * .5f, h * .5f - 7}, {w * .5f, h * .5f + 7}, cyan, 2);
        ImGui::TextUnformatted(play ? "E Push    Space Jump    Tab Edit" : "Wheel Speed    Q/E Height");
    } else {
        if (ImGui::Button("Play [Tab]")) {
            togglePlay();
            ImGui::End();
            return;
        }
        ImGui::SameLine();
        if (ImGui::Button("+ Box"))
            spawn(false);
        ImGui::SameLine();
        if (ImGui::Button("+ Ball"))
            spawn(true);
        ImGui::SameLine();
        if (pending.valid())
            ImGui::TextUnformatted("Importing...");
        else if (ImGui::Button("Import..."))
            showImportDialog();
        if (ImGui::Button("Save"))
            key(SDL_SCANCODE_F5, 0);
        ImGui::SameLine();
        if (ImGui::Button("Load"))
            key(SDL_SCANCODE_F9, 0);
        ImGui::SameLine();
        if (ImGui::Button("Undo"))
            restore(undo, redo);
        ImGui::SameLine();
        if (ImGui::Button("Redo"))
            restore(redo, undo);
    }
    if (!play && selected >= 0) {
        auto &a = layout[selected];
        ImGui::SeparatorText(names[selected].c_str());
        Pose edit = a;
        ImGui::PushItemWidth(14 * ImGui::GetFontSize());
        auto apply = [&](bool changed) {
            if (ImGui::IsItemActivated())
                checkpoint();
            if (changed) {
                a = edit;
                sync();
            }
        };
        apply(ImGui::DragFloat3("XYZ", &edit.position.x, .01f, -100, 100, "%.2f",
                                ImGuiSliderFlags_AlwaysClamp));
        apply(ImGui::DragFloat("Yaw", &edit.yaw, .5f, -360, 360, "%.1f", ImGuiSliderFlags_AlwaysClamp));
        apply(ImGui::DragFloat("Scale", &edit.scale, .002f, .05f, 5.f, "%.3f", ImGuiSliderFlags_AlwaysClamp));
        ImGui::PopItemWidth();
        if (ImGui::Button("Focus"))
            key(SDL_SCANCODE_F, 0);
        ImGui::SameLine();
        if (ImGui::Button("Floor"))
            key(SDL_SCANCODE_G, 0);
        auto b = meshes[selected]->bounds().transformed(a.matrix());
        auto m = cam.projectionMatrix(float(w) / h) * cam.viewMatrix();
        glm::vec2 lo(w, h), hi(0);
        bool front = true;
        for (int i = 0; i < 8; i++) {
            auto q =
                m * glm::vec4(i & 1 ? b.hi.x : b.lo.x, i & 2 ? b.hi.y : b.lo.y, i & 4 ? b.hi.z : b.lo.z, 1);
            if (q.w < .1f) {
                front = false;
                break;
            }
            auto pt = (glm::vec2(q) / q.w + 1.f) * glm::vec2(w, h) * .5f;
            lo = glm::min(lo, pt);
            hi = glm::max(hi, pt);
        }
        if (front && lo.x < hi.x && lo.y < hi.y)
            out->AddRect({lo.x, lo.y}, {hi.x, hi.y}, cyan, 5, 0, 1.5f);
        ImGui::SameLine();
        if (ImGui::Button("Delete"))
            key(SDL_SCANCODE_DELETE, 0);
    }
    if (help) {
        ImGui::SeparatorText("Controls");
        ImGui::TextUnformatted(
            "WASD Move   Shift Run   Q/E Height\nRMB Look   MMB Pan   Wheel Zoom\nLMB Select / orbit   Shift "
            "drag Move\n1-6 Select   F Focus   Home Reset camera\nArrows XZ   PgUp/Dn Y   R Rotate   +/- "
            "Scale\nB Box   N Ball   Del Hide   Backspace Reset\nCtrl I Import .blend / .glb\nCtrl Z/Y "
            "Undo/redo   F5/F9 Save/load\nH "
            "Hide UI   Esc Back/quit");
    }
    if (noticeTime > 0)
        ImGui::TextUnformatted(notice.c_str());
    ImGui::End();
}
void Editor::checkImport(const std::string &path) {
    auto before = layout;
    SDL_Event drop{};
    drop.type = SDL_EVENT_DROP_FILE;
    drop.drop.data = path.c_str();
    event(drop);
    if (!pending.valid())
        throw std::runtime_error("Drop did not start an import");
    pending.wait();
    pollImport();
    if (selected < figureCount || !layout[selected].asset)
        throw std::runtime_error("Import check failed: " + notice);
    const int slot = selected;
    auto after = layout;
    auto id = after[slot].asset;
    std::stringstream data;
    writeLayout(data, after);
    Layout restored = initial;
    if (!readGallery(data, restored) || restored != after || readSnapshot(id).indices.empty())
        throw std::runtime_error("Snapshot round trip failed");
    restore(undo, redo);
    if (layout != before)
        throw std::runtime_error("Import undo failed");
    restore(redo, undo);
    if (layout != after)
        throw std::runtime_error("Import redo failed");
    selected = slot;
    help = false;
    SDL_Log("Drop, snapshot, undo and redo OK");
}
void Editor::selfCheck() {
    auto require = [](bool ok) {
        if (!ok)
            throw std::runtime_error("Editor self-check failed");
    };
    cam = Camera({0, 1.18f, 0}, 4.24f, 90.f, 3.5f, 44.f);
    Layout legacy(4 + legacySlots), migrated = initial;
    legacy[2].position = {1.83f, .42f, -.41f};
    legacy[3].position = {-1.25f, .5f, 0};
    legacy[4].position = {1, 2, 3};
    std::stringstream save;
    writeLayout(save, legacy);
    require(readGallery(save, migrated));
    require(migrated[2].position == initial[2].position && migrated[3] == legacy[3]);
    require(migrated[4] == initial[4] && migrated[5] == initial[5] && migrated[figureCount] == legacy[4]);
    key(SDL_SCANCODE_5, 0);
    require(selected == 4);
    key(SDL_SCANCODE_6, 0);
    require(selected == 5);
    key(SDL_SCANCODE_B, 0);
    require(selected == figureCount && pick(cam.forward()) == figureCount);
    auto before = layout;
    key(SDL_SCANCODE_RIGHT, 0);
    require(layout != before);
    key(SDL_SCANCODE_Z, SDL_KMOD_CTRL);
    require(layout == before);
    key(SDL_SCANCODE_Y, SDL_KMOD_CTRL);
    require(layout != before);
    key(SDL_SCANCODE_DELETE, 0);
    require(!layout[figureCount].visible);
    key(SDL_SCANCODE_N, 0);
    auto saved = layout;
    key(SDL_SCANCODE_TAB, 0);
    require(play);
    key(SDL_SCANCODE_SPACE, 0);
    update(.05f);
    require(player.feet.y > 0);
    require(layout[figureCount + 1].position.y < saved[figureCount + 1].position.y);
    auto target = layout[figureCount + 1].position + V(0, .325f, 0);
    auto aim = target - cam.eyePosition();
    cam.look(0, glm::degrees(std::atan2(-aim.y, -aim.z)));
    key(SDL_SCANCODE_E, 0);
    require(velocity[figureCount + 1].z < -1);
    engine.render();
    key(SDL_SCANCODE_TAB, 0);
    require(!play && layout == saved);
    key(SDL_SCANCODE_BACKSPACE, 0);
    require(layout == initial);
    for (int i = 0; i < 8; i++)
        spawn(false);
    require(selected == figureCount + 14);
    std::stringstream extended;
    writeLayout(extended, layout);
    Layout loaded = initial;
    require(readGallery(extended, loaded) && loaded == layout);
    restore(undo, redo);
    require(selected == -1 && layout.size() == figureCount + 14);
    restore(redo, undo);
    require(layout == loaded);
    key(SDL_SCANCODE_BACKSPACE, 0);
    require(layout == initial);
    std::stringstream excessive("VKGALLERY 1 4000000000");
    require(!readGallery(excessive, loaded) && loaded != initial);
    cam = home;
    key(SDL_SCANCODE_3, 0);
    key(SDL_SCANCODE_F1, 0);
    update(.016f);
}
} // namespace vkeng
