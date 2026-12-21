#include "Editor.h"
#include "Hud.h"
#include <GLFW/glfw3.h>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <cstdio>
#include <stdexcept>

namespace vkeng {
namespace {
using V = glm::vec3;
Editor &editor(GLFWwindow *w) { return *static_cast<Editor *>(glfwGetWindowUserPointer(w)); }
constexpr int slots = 12;
constexpr char sceneFile[] = "gallery.vks";
// Older galleries stored the primitive slots immediately after the first four figures.
bool readGallery(std::istream &in, Layout &next) {
    if (readLayout(in, next)) return true;
    in.clear();
    in.seekg(0);
    Layout legacy(4 + slots);
    if (!readLayout(in, legacy)) return false;
    for (int i : {2, 3}) {
        V oldCenter(i == 2 ? 1.83f : -1.83f, .42f, -.41f);
        if (glm::distance(legacy[i].position, oldCenter) < .0001f)
            legacy[i].position = next[i].position;
    }
    std::copy_n(legacy.begin(), 4, next.begin());
    std::copy(legacy.begin() + 4, legacy.end(), next.begin() + figureCount);
    return true;
}
std::string number(float n) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.2f", n);
    return buf;
}
} // namespace
Editor::Editor(Engine &e, const GalleryActors &actors, const std::string &followerPath)
    : engine(e), cam(e.camera()), home(cam), meshes(actors.begin(), actors.end()),
      names{"COBALT", "EMBER", "ORBIT", "MATCHPOINT", "PIP", "RELAY"} {
    for (auto m : meshes) {
        auto mat = m->model();
        layout.push_back(
            {V(mat[3]), glm::degrees(std::atan2(mat[2].x, mat[2].z)), glm::length(V(mat[0])), true});
    }
    // A small fixed pool keeps GPU allocations out of interactive edits.
    for (int i = 0; i < slots; i++) {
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
        meshes.push_back(m);
        names.push_back((i % 2 ? "SPHERE " : "BOX ") + std::to_string(1 + i / 2));
        layout.push_back({{}, 0, .65f, false});
    }
    initial = layout;
    sync();
    if (!followerPath.empty())
        follower_.init(e, followerPath);
}
void Editor::message(std::string s) {
    notice = std::move(s);
    noticeTime = 2;
}
void Editor::sync() {
    for (size_t i = 0; i < layout.size(); i++) {
        auto m = meshes[i];
        m->setVisible(layout[i].visible);
        m->setModel(layout[i].matrix());
    }
    if (selected >= 0 && !layout[selected].visible)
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
    glfwSetInputMode(window, GLFW_CURSOR, enabled ? GLFW_CURSOR_DISABLED : GLFW_CURSOR_NORMAL);
    double x, y;
    glfwGetCursorPos(window, &x, &y);
    mouse = {x, y};
}
void Editor::togglePlay() {
    if (play) {
        play = false;
        follower_.deactivate();
        layout = savedEdit;
        sync();
        cam = previous;
        capture(false);
        return;
    }
    solids = {{{-.84f, 0, -.84f}, {.84f, .12f, .84f}},
              {{-2.87f, 0, -.9f}, {-1.89f, .42f, .08f}},
              {{1.89f, 0, -.9f}, {2.87f, .42f, .08f}},
              {{-1.48f, 0, .32f}, {-.80f, .167f, 1.f}},
              {{.80f, 0, .32f}, {1.48f, .167f, 1.f}},
              {{1.67f, 1.64f, -1.45f}, {3.16f, 2.53f, -1.29f}},
              // Static Poly Haven exhibits: pedestals, plant pots and the statue.
              {{-4.41f, 0, -2.82f}, {-3.79f, 1.04f, -2.18f}},
              {{3.60f, 0, -3.05f}, {4.70f, 1.30f, -1.95f}},
              {{4.90f, 0, -4.77f}, {5.54f, 1.06f, -4.13f}},
              {{-2.61f, 0, -2.61f}, {-2.09f, .56f, -2.09f}},
              {{2.86f, 0, -4.04f}, {3.44f, .50f, -3.46f}},
              {{-6.344f, 0, -5.798f}, {-3.556f, 2.262f, -3.002f}}};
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
    follower_.activate(cam);
    capture(true);
}
void Editor::push() {
    int id = pick(cam.forward());
    if (id < figureCount) {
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
        if (i < figureCount)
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
    for (size_t i = figureCount + int(sphere); i < layout.size(); i += 2)
        if (!layout[i].visible) {
            checkpoint();
            auto p = cam.eyePosition() + cam.forward() * 2.5f;
            p.y = std::max(0.f, p.y - .325f);
            layout[i] = {glm::clamp(p, V(-99), V(99)), 0, .65f, true};
            selected = int(i);
            sync();
            return;
        }
    message("ALL SLOTS USED");
}
int Editor::pick(V dir) const {
    float nearest = 1e6f;
    int result = -1;
    for (size_t i = 0; i < meshes.size(); i++)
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
    glfwGetWindowSize(window, &w, &h);
    if (w <= 0 || h <= 0)
        return cam.forward();
    return cam.ray(2 * mouse.x / w - 1, 2 * mouse.y / h - 1, float(w) / h);
}
void Editor::button(int b, int action, int mods) {
    if (play)
        return;
    bool down = action == GLFW_PRESS;
    if (b == GLFW_MOUSE_BUTTON_RIGHT) {
        fly = down;
        capture(fly);
        return;
    }
    if (fly)
        return;
    if (b == GLFW_MOUSE_BUTTON_MIDDLE) {
        pan = down;
        return;
    }
    if (b != GLFW_MOUSE_BUTTON_LEFT)
        return;
    if (down) {
        left = true;
        start = mouse;
        dragged = false;
        if (mods & GLFW_MOD_SHIFT) {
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
    if (fly || play)
        cam.look(d.x * .135f, d.y * .135f);
    else if (pan)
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
    bool ctrl = mods & GLFW_MOD_CONTROL;
    if (k == GLFW_KEY_F1) {
        help = !help;
        hud = true;
        return;
    }
    if (k == GLFW_KEY_H) {
        hud = !hud;
        help = false;
        return;
    }
    if (k == GLFW_KEY_ESCAPE) {
        if (help)
            help = false;
        else if (play)
            togglePlay();
        else if (fly) {
            fly = false;
            capture(false);
        } else if (window)
            glfwSetWindowShouldClose(window, 1);
        return;
    }
    if (k == GLFW_KEY_TAB) {
        togglePlay();
        return;
    }
    if (play) {
        if (k == GLFW_KEY_SPACE)
            jump = true;
        if (k == GLFW_KEY_E)
            push();
        return;
    }
    if (dragged)
        return;
    if (ctrl && k == GLFW_KEY_Z) {
        restore(undo, redo);
        return;
    }
    if (ctrl && k == GLFW_KEY_Y) {
        restore(redo, undo);
        return;
    }
    if (k == GLFW_KEY_F5) {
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
    if (k == GLFW_KEY_F9) {
        std::ifstream in(sceneFile);
        Layout next = initial;
        if (!readGallery(in, next)) {
            message("LOAD FAILED");
            return;
        }
        checkpoint();
        layout = next;
        sync();
        message("SCENE LOADED");
        return;
    }
    if (k == GLFW_KEY_HOME) {
        cam = home;
        selected = -1;
        return;
    }
    if (k == GLFW_KEY_BACKSPACE) {
        checkpoint();
        layout = initial;
        sync();
        return;
    }
    if (k == GLFW_KEY_B || k == GLFW_KEY_N) {
        spawn(k == GLFW_KEY_N);
        return;
    }
    if (k >= GLFW_KEY_1 && k < GLFW_KEY_1 + figureCount) {
        int i = k - GLFW_KEY_1;
        selected = layout[i].visible ? i : -1;
        return;
    }
    if (selected < 0)
        return;
    auto &p = layout[selected];
    float step = (mods & GLFW_MOD_SHIFT) ? .25f : .05f;
    if (k == GLFW_KEY_F) {
        auto b = meshes[selected]->bounds().transformed(p.matrix());
        cam = Camera((b.lo + b.hi) * .5f, glm::length(b.hi - b.lo) * 1.25f, cam.yaw(), cam.pitch(), 46);
        return;
    }
    auto next = p;
    switch (k) {
    case GLFW_KEY_DELETE:
        next.visible = false;
        break;
    case GLFW_KEY_LEFT:
        next.position.x -= step;
        break;
    case GLFW_KEY_RIGHT:
        next.position.x += step;
        break;
    case GLFW_KEY_UP:
        next.position.z -= step;
        break;
    case GLFW_KEY_DOWN:
        next.position.z += step;
        break;
    case GLFW_KEY_PAGE_UP:
        next.position.y += step;
        break;
    case GLFW_KEY_PAGE_DOWN:
        next.position.y -= step;
        break;
    case GLFW_KEY_R:
        next.yaw = std::remainder(next.yaw + ((mods & GLFW_MOD_SHIFT) ? -15 : 15), 360.f);
        break;
    case GLFW_KEY_EQUAL:
        next.scale *= 1.1f;
        break;
    case GLFW_KEY_MINUS:
        next.scale /= 1.1f;
        break;
    case GLFW_KEY_G:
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
void Editor::attach(GLFWwindow *w) {
    window = w;
    glfwSetWindowUserPointer(w, this);
    glfwSetFramebufferSizeCallback(w,
                                   [](GLFWwindow *w, int, int) { editor(w).engine.onFramebufferResize(); });
    glfwSetKeyCallback(w, [](GLFWwindow *w, int k, int, int action, int mods) {
        bool repeat = (k >= GLFW_KEY_RIGHT && k <= GLFW_KEY_PAGE_DOWN) || k == GLFW_KEY_MINUS ||
                      k == GLFW_KEY_EQUAL || k == GLFW_KEY_R;
        if (action == GLFW_PRESS || (action == GLFW_REPEAT && repeat))
            editor(w).key(k, mods);
    });
    glfwSetWindowFocusCallback(w, [](GLFWwindow *w, int focused) {
        if (!focused) {
            auto &e = editor(w);
            if (e.play)
                e.togglePlay();
            e.fly = false;
            e.capture(false);
        }
    });
    glfwSetCursorPosCallback(w, [](GLFWwindow *w, double x, double y) { editor(w).cursor({x, y}); });
    glfwSetMouseButtonCallback(w,
                               [](GLFWwindow *w, int b, int a, int mods) { editor(w).button(b, a, mods); });
    glfwSetScrollCallback(w, [](GLFWwindow *w, double, double y) {
        auto &e = editor(w);
        if (e.fly)
            e.speed = glm::clamp(e.speed * std::pow(1.2f, float(y)), .15f, 32.f);
        else if (!e.play)
            e.cam.zoom(float(y) * .1f);
    });
    capture(false);
}
void Editor::startPlay() {
    if (!play)
        togglePlay();
}
void Editor::update(float dt) {
    dt = glm::clamp(dt, 0.f, .1f);
    auto down = [&](int k) { return window && glfwGetKey(window, k) == GLFW_PRESS; };
    auto forward = cam.forward();
    if (play)
        forward = glm::normalize(V(forward.x, 0, forward.z));
    V dir = forward * float(down(GLFW_KEY_W) - down(GLFW_KEY_S)) +
            cam.right() * float(down(GLFW_KEY_D) - down(GLFW_KEY_A));
    if (!play)
        dir.y += down(GLFW_KEY_E) - down(GLFW_KEY_Q);
    dir /= std::max(1.f, glm::length(dir));
    bool sprint = down(GLFW_KEY_LEFT_SHIFT) || down(GLFW_KEY_RIGHT_SHIFT);
    if (play) {
        accumulator += dt;
        while (accumulator >= Player::step) {
            simulate();
            player.tick(dir * (sprint ? 5.f : 2.55f), jump, solids);
            accumulator -= Player::step;
            jump = false;
        }
        cam.move(player.feet + V(0, 1.58f, 0) - cam.eyePosition());
        follower_.update(dt, cam, glm::length(dir) * (sprint ? 5.f : 2.55f));
    } else if (!down(GLFW_KEY_LEFT_CONTROL) && !down(GLFW_KEY_RIGHT_CONTROL))
        cam.move(dir * (speed * dt * (sprint ? 3 : 1)));
    elapsed += dt;
    frames++;
    noticeTime -= dt;
    if (elapsed >= .4f) {
        fps = int(frames / elapsed + .5f);
        elapsed = 0;
        frames = 0;
    }
    int w = engine.width(), h = engine.height();
    if (window)
        glfwGetFramebufferSize(window, &w, &h);
    if (w > 0 && h > 0)
        overlay(w, h);
}
void Editor::overlay(int w, int h) {
    if (!hud) {
        engine.setOverlay({});
        return;
    }
    Hud ui(w, h);
    float p = ui.pixel;
    auto row = [&](float y, std::string s, V color = Hud::textColor) {
        ui.rect(6 * p, y, (help && y >= 51 * p && y < h - 20 * p ? 282.f : float(s.size() * 6 + 10)) * p,
                13 * p, Hud::dark);
        ui.text(11 * p, y + 3 * p, s, color);
    };
    std::string mode = play ? "PLAY" : fly ? "FLY" : "EDIT";
    row(6 * p, mode + "   " + (fps ? std::to_string(fps) + " FPS" : "VKENGINE") + "   F1 HELP", Hud::accent);
    if (play || fly) {
        ui.rect(w * .5f - 4 * p, h * .5f - p / 2, 8 * p, p, Hud::accent, 0);
        ui.rect(w * .5f - p / 2, h * .5f - 4 * p, p, 8 * p, Hud::accent, 0);
    }
    if (!play && selected >= 0) {
        auto &a = layout[selected];
        row(20 * p, names[selected] + "   YAW " + number(a.yaw) + "   SCALE " + number(a.scale));
        row(33 * p,
            "XYZ  " + number(a.position.x) + "  " + number(a.position.y) + "  " + number(a.position.z));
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
        if (front)
            for (int x : {-1, 1})
                for (int y : {-1, 1}) {
                    auto a = x > 0 ? lo.x : hi.x, b = y > 0 ? lo.y : hi.y;
                    ui.rect(a, b, 9 * p * x, p * y, Hud::accent, .002f);
                    ui.rect(a, b, p * x, 9 * p * y, Hud::accent, .002f);
                }
    }
    if (help) {
        float y = 51 * p;
        for (auto line : {"TAB  PLAY / EDIT     H  HIDE HUD", "PLAY  E PUSH BOX OR SPHERE",
                          "WASD  MOVE    SHIFT  RUN    SPACE  JUMP", "RMB  LOOK     Q/E  DOWN/UP    MMB  PAN",
                          "LMB  SELECT / ORBIT    WHEEL  ZOOM", "SHIFT DRAG  MOVE     1-6 SELECT    F FOCUS",
                          "ARROWS  XZ    PGUP/DN  Y    G  FLOOR",
                          "R  ROTATE    SHIFT R  REVERSE    -/+  SIZE", "B  BOX    N  SPHERE    DEL  REMOVE",
                          "CTRL Z/Y  UNDO/REDO   BACKSPACE  RESET", "F5  SAVE    F9  LOAD    HOME  CAMERA"}) {
            row(y, line);
            y += 13 * p;
        }
    }
    if (noticeTime > 0)
        row(h - 20 * p, notice, Hud::accent);
    else if (!help)
        row(h - 20 * p,
            play ? "WASD MOVE   SPACE JUMP   E PUSH   TAB EDIT" : "RMB LOOK   WASD MOVE   TAB PLAY");
    engine.setOverlay(ui.vertices);
}
void Editor::selfCheck() {
    auto require = [](bool ok) {
        if (!ok)
            throw std::runtime_error("Editor self-check failed");
    };
    cam = Camera({0, 1.18f, 0}, 4.24f, 90.f, 3.5f, 44.f);
    Layout legacy(4 + slots), migrated = initial;
    legacy[2].position = {1.83f, .42f, -.41f};
    legacy[3].position = {-1.25f, .5f, 0};
    legacy[4].position = {1, 2, 3};
    std::stringstream save;
    writeLayout(save, legacy);
    require(readGallery(save, migrated));
    require(migrated[2].position == initial[2].position && migrated[3] == legacy[3]);
    require(migrated[4] == initial[4] && migrated[5] == initial[5] && migrated[figureCount] == legacy[4]);
    key(GLFW_KEY_5, 0);
    require(selected == 4);
    key(GLFW_KEY_6, 0);
    require(selected == 5);
    key(GLFW_KEY_B, 0);
    require(selected == figureCount && pick(cam.forward()) == figureCount);
    auto before = layout;
    key(GLFW_KEY_RIGHT, 0);
    require(layout != before);
    key(GLFW_KEY_Z, GLFW_MOD_CONTROL);
    require(layout == before);
    key(GLFW_KEY_Y, GLFW_MOD_CONTROL);
    require(layout != before);
    key(GLFW_KEY_DELETE, 0);
    require(!layout[figureCount].visible);
    key(GLFW_KEY_N, 0);
    auto saved = layout;
    key(GLFW_KEY_TAB, 0);
    require(play);
    if (follower_.ready())
        require(follower_.active() && follower_.mesh()->visible());
    key(GLFW_KEY_SPACE, 0);
    update(.05f);
    require(player.feet.y > 0);
    require(layout[figureCount + 1].position.y < saved[figureCount + 1].position.y);
    auto target = layout[figureCount + 1].position + V(0, .325f, 0);
    auto aim = target - cam.eyePosition();
    cam.look(0, glm::degrees(std::atan2(-aim.y, -aim.z)));
    key(GLFW_KEY_E, 0);
    require(velocity[figureCount + 1].z < -1);
    engine.renderHeadlessFrame();
    key(GLFW_KEY_TAB, 0);
    require(!play && layout == saved);
    if (follower_.ready())
        require(!follower_.active() && !follower_.mesh()->visible());
    key(GLFW_KEY_BACKSPACE, 0);
    require(layout == initial);
    cam = home;
    key(GLFW_KEY_3, 0);
    key(GLFW_KEY_F1, 0);
    update(.016f);
}
} // namespace vkeng
