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
    Gallery &gallery;
    World world, savedEdit;
    std::unordered_map<std::string, Mesh *> prototypes;
    struct Draw {
        Mesh *mesh;
        Mesh *source;
    };
    std::vector<Draw> draws;
    struct Moving {
        Entity entity;
        size_t collider;
    };
    std::vector<Moving> moving;
    Entity selected{};
    int filter = -1, savedFilter = -1;
    bool treeOpen = false;
    Mesh *prototype(Entity) const;
    bool shown(Entity) const;
    void ensureGallery();
    void colliders();
    void inspector();
    void hierarchy();
    bool load(std::istream &);
    struct Asset {
        Mesh *prototype;
        std::string name;
    };
    std::unordered_map<uint64_t, Asset> assets;

    std::future<ImportedModel> pending;
    std::string pendingName;
    void registerModel(ImportedModel model, std::string name);
    void place(uint64_t id);
    void startImport(std::string path);
    void pollImport();
    void showImportDialog();
    std::vector<World> undo, redo;
    std::vector<Bounds> solids;
    Player player;

    void simulate();
    void push();
    int fps = 0, frames = 0;
    bool play = false, fly = false, jump = false, help = false, hud = true, left = false, dragged = false,
         pan = false;
    glm::vec2 mouse{}, start{};
    glm::vec3 grab{};
    float speed = 2.6f, elapsed = 0, accumulator = 0, noticeTime = 0;
    std::string notice;
    void message(std::string s);
    void capture(bool enabled);
    void checkpoint();
    void remember(World old);
    void restore(std::vector<World> &from, std::vector<World> &to);
    void key(int key, int mods);
    void button(int button, int action, int mods);
    void cursor(glm::vec2 pos);
    Entity pick(glm::vec3 dir) const;
    glm::vec3 mouseRay() const;
    void spawn(bool sphere);
    void sync();
    void togglePlay();
    void overlay();

  public:
    Editor(Engine &, Gallery &, bool empty);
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
