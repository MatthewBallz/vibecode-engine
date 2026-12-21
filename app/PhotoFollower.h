#pragma once
#include "Camera.h"
#include "Mesh.h"
#include <string>

namespace vkeng {
class Engine;

// World-space billboard of the photo companion. In Play mode it floats to the
// right of and slightly below the player's view, smoothly trailing the player
// as they walk, run, turn and jump. It is unlit so the picture stays bright.
// The quad always faces the camera and slides closer to the eye (shrinking in
// proportion) when the ideal spot would leave the room, so it never clips
// through the back wall or the floor.
class PhotoFollower {
public:
    // Loads the picture, builds the billboard quad and adds it to the engine
    // scene graph. The mesh stays hidden until activate() is called.
    bool init(Engine &engine, const std::string &texturePath);
    bool ready() const { return mesh_ != nullptr; }
    bool active() const { return active_; }
    Mesh *mesh() const { return mesh_; }

    // Jump straight to the ideal spot for `cam` and become visible.
    void activate(const Camera &cam);
    // Hide the companion (used in Edit mode).
    void deactivate();
    // Ease toward the ideal spot, bob gently and face the camera. `speed` is
    // the player's horizontal speed in m/s and drives the bob rate.
    void update(float dt, const Camera &cam, float speed);

private:
    Mesh *mesh_ = nullptr;
    glm::vec3 position_{0.0f};
    bool active_ = false;
    float scale_ = 1.0f;
    float phase_ = 0.0f;
};
} // namespace vkeng
