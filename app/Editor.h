#pragma once
#include "Engine.h"
#include "DemoScene.h"
#include "PhotoFollower.h"
namespace vkeng {
class Editor {
    Engine &engine;
    Camera &cam;
    Camera home, previous;
    GLFWwindow *window = nullptr;
    std::vector<Mesh *> meshes;
    std::vector<std::string> names;
    Layout layout, initial;
    std::vector<Layout> undo, redo;
    std::vector<Bounds> solids;
    Player player;
    PhotoFollower follower_;
    Layout savedEdit;
    std::vector<glm::vec3> velocity;
    void simulate();
    void push();
    int selected = -1, fps = 0, frames = 0;
    bool play = false, fly = false, jump = false, help = false, hud = true, left = false, dragged = false,
         pan = false;
    glm::vec2 mouse{}, start{};
    glm::vec3 grab{};
    float speed = 2.6f, elapsed = 0, accumulator = 0, noticeTime = 0;
    std::string notice;
    void message(std::string s);
    void capture(bool enabled);
    void checkpoint();
    void restore(std::vector<Layout> &from, std::vector<Layout> &to);
    void key(int key, int mods);
    void button(int button, int action, int mods);
    void cursor(glm::vec2 pos);
    int pick(glm::vec3 dir) const;
    glm::vec3 mouseRay() const;
    void spawn(bool sphere);
    void sync();
    void togglePlay();
    void overlay(int width, int height);

  public:
    // `followerPath` is the photo companion card shown in Play mode; when empty
    // or unreadable the companion is simply disabled.
    Editor(Engine &, const GalleryActors &, const std::string &followerPath = {});
    void attach(GLFWwindow *);
    void update(float dt);
    // Enter Play mode programmatically (used by --play).
    void startPlay();
    void selfCheck();
};
} // namespace vkeng
