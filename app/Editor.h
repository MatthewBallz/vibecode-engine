#pragma once
#include "Engine.h"
#include "DemoScene.h"
#include "Import.h"
#include <future>
#include <unordered_map>
#include <SDL3/SDL.h>
namespace vkeng {
class Editor {
    Engine &engine;
    Camera &cam;
    Camera home, previous;
    SDL_Window *window = nullptr;
    std::vector<Mesh *> meshes;
    std::vector<std::string> names;
    Layout layout, initial;
    std::array<Mesh *, 2> primitives{};
    struct Asset {
        Mesh *prototype;
        std::string name;
    };
    std::unordered_map<uint64_t, Asset> assets;
    std::vector<uint64_t> bound;
    std::future<ImportedModel> pending;
    std::string pendingName;
    void registerModel(ImportedModel model, std::string name);
    void place(uint64_t id);
    void startImport(std::string path);
    void pollImport();
    void showImportDialog();
    std::vector<Layout> undo, redo;
    std::vector<Bounds> solids;
    Player player;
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
    void overlay();

  public:
    Editor(Engine &, const GalleryActors &);
    void attach(SDL_Window *w) {
        window = w;
        capture(false);
    }
    void event(const SDL_Event &);
    bool quitting = false;
    void update(float dt);
    void selfCheck();
    void checkImport(const std::string &path);
    void importNow(const std::string &path);
};
} // namespace vkeng
