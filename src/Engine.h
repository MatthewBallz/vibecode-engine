#pragma once
#include <vulkan/vulkan.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include "VulkanContext.h"
#include "Mesh.h"
#include "Camera.h"
#include "Texture.h"

struct GLFWwindow;

namespace vkeng {

// Mirrors the SceneUBO block in the shaders (std140, 192 bytes).
struct SceneUBO {
    glm::mat4 view;       // 64
    glm::mat4 proj;       // 64
    glm::vec4 lightDir;   // 16  xyz = direction TOWARD the light
    glm::vec4 lightColor; // 16  xyz = light radiance
    glm::vec4 viewPos;    // 16  xyz = camera world position
    glm::vec4 ambient;    // 16  xyz = ambient radiance
};
static_assert(sizeof(SceneUBO) == 192, "SceneUBO must be 192 bytes");

struct EngineConfig {
    uint32_t width = 2560;
    uint32_t height = 1440;
    bool headless = false;
};

// Owns the Vulkan context, the scene graph and all GPU resources. Windowed
// mode renders to a GLFW-created swapchain; headless mode renders offscreen
// and exposes the pixels for readback. All textures created through the
// Engine are owned by it and released on shutdown (no leaks, no dangling
// handles handed to Meshes).
class Engine {
public:
    Engine();
    ~Engine();
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    bool initWindowed(GLFWwindow* window, const EngineConfig& cfg);
    bool initHeadless(const EngineConfig& cfg);
    void shutdown();

    // ---- textures (all owned by the Engine) ----
    // Create a texture from tightly packed RGBA8 pixels.
    Texture* createTexture(uint32_t width, uint32_t height, const void* rgba,
                           const TextureParams& params = {});
    // Decode an image file (PNG/JPEG/...) and upload it. Returns nullptr on failure.
    Texture* loadTextureFile(const std::string& path, const TextureParams& params = {});
    // Procedural checkerboard; useful for showing ground perspective.
    Texture* makeCheckerTexture(uint32_t cells,
                                glm::vec3 a = glm::vec3(0.9f),
                                glm::vec3 b = glm::vec3(0.25f, 0.3f, 0.35f));
    // 1x1 white texture (created during init).
    Texture* defaultTexture() const { return defaultTex_; }

    // ---- scene ----
    // Adds a mesh textured with `texture` (must outlive the mesh; the Engine
    // owns it). Returns nullptr if geometry is empty or allocation failed.
    Mesh* addMesh(const std::vector<Vertex>& verts, const std::vector<uint32_t>& indices,
                  Texture* texture);
    // Quads in clip space, submitted after the scene.
    void setOverlay(const std::vector<Vertex>& vertices);
    void setLight(glm::vec3 dirTowardLight, glm::vec3 color, glm::vec3 ambient);

    Camera& camera() { return camera_; }
    VulkanContext& ctx() { return ctx_; }
    uint32_t width() const { return cfg_.width; }
    uint32_t height() const { return cfg_.height; }

    // Override where SPIR-V is loaded from (defaults to the build-time dir).
    void setShaderDirectory(std::string dir) { shaderDirectory_ = std::move(dir); }

    // ---- rendering ----
    void renderWindowedFrame();
    // Renders one frame offscreen; RGBA8 pixels land in headlessPixels().
    void renderHeadlessFrame();
    const std::vector<uint8_t>& headlessPixels() const { return headlessPixels_; }

    // Called by the host (GLFW framebuffer-size callback) to request swapchain
    // recreation on the next frame.
    void onFramebufferResize() { framebufferResized_ = true; }

private:
    void createDescriptorLayouts();
    void createDescriptorPool();
    void createSceneResources();
    void createDefaultTexture();
    void createRenderTargets(uint32_t w, uint32_t h);
    void destroyRenderTargets();
    void createSwapchain();
    void cleanupSwapchain();
    void recreateSwapchain();
    void createOffscreen();
    void createRenderPass(vk::Format colorFormat);
    void createGraphicsPipeline();
    void createFramebuffers();
    void updateSceneUBO();
    void recordSceneDraws(vk::CommandBuffer cmd, vk::Extent2D extent);
    void recordCommandBuffer(vk::CommandBuffer cmd, vk::Framebuffer fb, vk::Extent2D extent);
    static vk::Format findSupportedFormat(vk::PhysicalDevice physical,
                                          const std::vector<vk::Format>& candidates,
                                          vk::FormatFeatureFlags feats);
    void readbackOffscreen();

    VulkanContext ctx_;
    EngineConfig cfg_;
    Camera camera_;
    GLFWwindow* window_ = nullptr;
    std::string shaderDirectory_;

    // Dynamic dispatch for extension functions (swapchain, surface caps).
    vk::detail::DispatchLoaderDynamic dispatch_{};

    // descriptors
    vk::DescriptorSetLayout sceneSetLayout_{};
    vk::DescriptorSetLayout objectSetLayout_{};
    vk::PipelineLayout pipelineLayout_{};
    vk::DescriptorPool descriptorPool_{};
    vk::Buffer sceneUBO_{};
    void* sceneUBOMapped_ = nullptr;
    vk::DescriptorSet sceneSet_{};

    // pass / pipeline
    vk::RenderPass renderPass_{};
    vk::Pipeline pipeline_{};
    vk::PipelineCache pipelineCache_{};
    vk::Format depthFormat_{};

    // depth (shared, sized to the current render target)
    vk::Image depthImage_{};
    vk::DeviceMemory depthMemory_{};
    vk::ImageView depthView_{};
    vk::SampleCountFlagBits samples_ = vk::SampleCountFlagBits::e1;
    vk::Image msColor_{};
    vk::ImageView msView_{};
    vk::DeviceMemory msMemory_{};
    vk::Framebuffer makeFramebuffer(vk::ImageView target, vk::Extent2D extent);

    // windowed / swapchain
    vk::SurfaceKHR surface_{};
    vk::SwapchainKHR swapchain_{};
    vk::Format swapchainFormat_{};
    vk::ColorSpaceKHR swapchainColorSpace_{};
    vk::Extent2D swapchainExtent_{0, 0};
    std::vector<vk::Image> swapchainImages_;
    std::vector<vk::ImageView> swapchainViews_;
    std::vector<vk::Framebuffer> swapchainFbs_;
    std::vector<vk::Fence> inFlightFences_;
    vk::Semaphore imageAvailableSemaphore_{};
    std::vector<vk::Semaphore> presentSemaphores_;
    uint32_t currentFrame_ = 0;
    static constexpr uint32_t maxFramesInFlight_ = 1;
    bool framebufferResized_ = false;
    // One command pool + one command buffer per frame in flight, so resetting
    // a pool never touches a command buffer another in-flight frame is using.
    std::vector<vk::CommandPool> frameCommandPools_;
    std::vector<vk::CommandBuffer> frameCommandBuffers_;

    // offscreen (headless)
    vk::Image offscreenColor_{};
    vk::DeviceMemory offscreenColorMem_{};
    vk::ImageView offscreenColorView_{};
    vk::Framebuffer offscreenFb_{};
    vk::Buffer readbackBuffer_{};
    std::vector<uint8_t> headlessPixels_;

    // resources
    Mesh* overlay_ = nullptr;
    Texture* defaultTex_ = nullptr;
    std::vector<std::unique_ptr<Texture>> textures_;
    std::vector<std::unique_ptr<Mesh>> meshes_;
    bool shutdownDone_ = false;

    glm::vec3 lightDir_ = glm::normalize(glm::vec3(0.4f, 0.85f, 0.35f));
    glm::vec3 lightColor_ = glm::vec3(1.0f, 0.98f, 0.94f);
    glm::vec3 ambient_ = glm::vec3(0.18f, 0.2f, 0.25f);
};

} // namespace vkeng