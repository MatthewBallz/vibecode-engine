#pragma once
#define GLM_FORCE_RADIANS
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

namespace vkeng {

// Orbit camera: looks at `target` from a spherical offset controlled by
// yaw/pitch/distance. Provides perspective projection + view matrices.
class Camera {
  public:
    Camera() = default;
    Camera(glm::vec3 target, float distance, float yawDeg, float pitchDeg, float fovYDeg = 45.0f,
           float nearPlane = 0.1f, float farPlane = 200.0f)
        : target_(target), distance_(distance), yaw_(yawDeg), pitch_(pitchDeg), fovY_(fovYDeg),
          near_(nearPlane), far_(farPlane) {}

    // --- input handlers (platform input) ---
    void orbit(float dxDeg, float dyDeg) {
        yaw_ += dxDeg;
        pitch_ += dyDeg;
        // Clamp pitch to avoid flipping over the pole.
        if (pitch_ > 89.0f)
            pitch_ = 89.0f;
        if (pitch_ < -89.0f)
            pitch_ = -89.0f;
    }
    void zoom(float delta) {
        distance_ *= (1.0f - delta);
        if (distance_ < 0.5f)
            distance_ = 0.5f;
        if (distance_ > 500.0f)
            distance_ = 500.0f;
    }

    glm::vec3 forward() const { return glm::normalize(target_ - eyePosition()); }
    glm::vec3 right() const { return glm::normalize(glm::cross(forward(), glm::vec3(0, 1, 0))); }
    void move(glm::vec3 delta) { target_ += delta; }
    void look(float dx, float dy) {
        auto eye = eyePosition();
        orbit(dx, dy);
        move(eye - eyePosition());
    }
    glm::vec3 ray(float x, float y, float aspect) const {
        auto p = glm::inverse(projectionMatrix(aspect) * viewMatrix()) * glm::vec4(x, y, .5f, 1);
        return glm::normalize(glm::vec3(p) / p.w - eyePosition());
    }

    void setTarget(glm::vec3 t) { target_ = t; }
    void setPosition(float yaw, float pitch, float dist) {
        yaw_ = yaw;
        pitch_ = pitch;
        distance_ = dist;
    }

    glm::vec3 eyePosition() const {
        float y = glm::radians(yaw_);
        float p = glm::radians(pitch_);
        glm::vec3 offset(distance_ * std::cos(p) * std::cos(y), distance_ * std::sin(p),
                         distance_ * std::cos(p) * std::sin(y));
        return target_ + offset;
    }

    glm::mat4 viewMatrix() const { return glm::lookAt(eyePosition(), target_, glm::vec3(0.0f, 1.0f, 0.0f)); }

    glm::mat4 projectionMatrix(float aspect) const {
        // Vulkan clip space uses a [0,1] depth range (right-handed), unlike
        // OpenGL's [-1,1]; perspectiveRH_ZO produces exactly that.
        // Vulkan's framebuffer y-axis grows downward (NDC y=+1 lands on the
        // bottom row), so flip the projection's y row to keep the image upright
        // for both the swapchain present and the offscreen readback.
        glm::mat4 p = glm::perspectiveRH_ZO(glm::radians(fovY_), aspect, near_, far_);
        p[1][1] *= -1.0f;
        return p;
    }

    float yaw() const { return yaw_; }
    float pitch() const { return pitch_; }
    float distance() const { return distance_; }

  private:
    glm::vec3 target_{0.0f, 0.0f, 0.0f};
    float distance_ = 6.0f;
    float yaw_ = 45.0f;
    float pitch_ = 25.0f;
    float fovY_ = 45.0f;
    float near_ = 0.1f;
    float far_ = 200.0f;
};

} // namespace vkeng
