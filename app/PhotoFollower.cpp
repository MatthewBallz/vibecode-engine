#include "PhotoFollower.h"
#include "Engine.h"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <vector>

namespace vkeng {
namespace {

// Aspect ratio of the companion picture (918 x 240 screenshot).
constexpr float kAspect = 918.0f / 240.0f;
// Billboard size in metres at the resting distance.
constexpr float kWidth = 0.82f;
constexpr float kHeight = kWidth / kAspect;
// Ideal offset from the player's eye in camera space: ahead, to the right and
// slightly below, clear of the crosshair.
constexpr float kAhead = 1.70f;
constexpr float kRight = 0.55f;
constexpr float kDown = 0.38f;
// Follow stiffness (1/s). Running at 5 m/s leaves a ~0.4 m trail.
constexpr float kFollow = 12.0f;

struct CameraBasis {
    glm::vec3 forward, right, up;
};

CameraBasis basisOf(const Camera &cam) {
    CameraBasis b;
    b.forward = cam.forward();
    // Camera::right() normalizes cross(forward, worldUp); the camera pitch is
    // clamped to +-89 degrees so this is always well defined.
    b.right = cam.right();
    b.up = glm::cross(b.right, b.forward);
    return b;
}

// Computes the follower's ideal world position and scale for `cam`. The offset
// from the eye is shortened (and the quad scaled to match) whenever the spot
// would leave the room, keeping the card in front of walls and above the floor
// while preserving its on-screen size and position.
void idealSpot(const Camera &cam, const CameraBasis &b, glm::vec3 &target, float &scale) {
    const glm::vec3 eye = cam.eyePosition();
    const glm::vec3 offset = b.forward * kAhead + b.right * kRight - b.up * kDown;
    float t = 1.0f;
    const auto limitLow = [&](float eyeValue, float dir, float lo) {
        if (dir < -1e-5f) t = std::min(t, std::max(0.0f, (lo - eyeValue) / dir));
    };
    const auto limitHigh = [&](float eyeValue, float dir, float hi) {
        if (dir > 1e-5f) t = std::min(t, std::max(0.0f, (hi - eyeValue) / dir));
    };
    // Room interior: back wall at z = -6, floor at y = 0, invisible play bounds.
    limitLow(eye.x, offset.x, -6.9f);
    limitHigh(eye.x, offset.x, 6.9f);
    limitLow(eye.y, offset.y, 0.15f);
    limitLow(eye.z, offset.z, -5.93f);
    limitHigh(eye.z, offset.z, 7.0f);
    t = std::clamp(t, 0.05f, 1.0f);
    target = eye + offset * t;
    scale = t;
}

void applyBillboard(Mesh *mesh, const glm::vec3 &position, const CameraBasis &b, float scale) {
    // Local +X -> camera right, +Y -> camera up, +Z -> toward the camera.
    glm::mat4 m(1.0f);
    m[0] = glm::vec4(b.right * scale, 0.0f);
    m[1] = glm::vec4(b.up * scale, 0.0f);
    m[2] = glm::vec4(-b.forward, 0.0f);
    m[3] = glm::vec4(position, 1.0f);
    mesh->setModel(m);
}

} // namespace

bool PhotoFollower::init(Engine &engine, const std::string &texturePath) {
    if (mesh_) return true;
    TextureParams params;
    params.format = vk::Format::eR8G8B8A8Srgb; // hardware sRGB -> linear decode
    params.mipmaps = true;
    params.addressMode = vk::SamplerAddressMode::eClampToEdge;
    Texture *texture = engine.loadTextureFile(texturePath, params);
    if (!texture) {
        std::cerr << "[follower] photo companion texture not loaded from '" << texturePath
                  << "'; the companion is disabled\n";
        return false;
    }
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    Mesh::makeQuad(vertices, indices, kWidth, kHeight);
    mesh_ = engine.addMesh(vertices, indices, texture);
    if (!mesh_) return false;
    mesh_->setColor(glm::vec4(1.0f));
    mesh_->setUnlit(true); // bypass scene lighting: the screenshot must stay readable
    mesh_->setVisible(false);
    active_ = false;
    return true;
}

void PhotoFollower::activate(const Camera &cam) {
    active_ = true;
    phase_ = 0.0f;
    if (!mesh_) return;
    const CameraBasis basis = basisOf(cam);
    glm::vec3 target(0.0f);
    float scale = 1.0f;
    idealSpot(cam, basis, target, scale);
    position_ = target;
    scale_ = scale;
    applyBillboard(mesh_, position_, basis, scale_);
    mesh_->setVisible(true);
}

void PhotoFollower::deactivate() {
    active_ = false;
    if (mesh_) mesh_->setVisible(false);
}

void PhotoFollower::update(float dt, const Camera &cam, float speed) {
    if (!active_ || !mesh_) return;
    dt = std::max(dt, 0.0f);
    const CameraBasis basis = basisOf(cam);
    glm::vec3 target(0.0f);
    float scale = 1.0f;
    idealSpot(cam, basis, target, scale);

    // Exponential smoothing is frame-rate independent; dt == 0 keeps the state.
    const float blend = 1.0f - std::exp(-kFollow * dt);
    position_ += (target - position_) * blend;
    scale_ += (scale - scale_) * blend;

    // A gentle bob that quickens with movement keeps the companion feeling alive.
    phase_ += dt * (1.6f + 0.45f * std::clamp(speed, 0.0f, 8.0f));
    const glm::vec3 bobbed = position_ + basis.up * (0.02f * std::sin(phase_) * scale_);
    applyBillboard(mesh_, bobbed, basis, scale_);
}

} // namespace vkeng
