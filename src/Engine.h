#pragma once
#include <vulkan/vulkan.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <vector>
#include <string>
#include <memory>
#include <cstdint>
#include "VulkanContext.h"
#include "Mesh.h"
#include "Camera.h"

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
    uint32_t width = 1280;
    uint32_t height = 720;
    bool headless = false;
};

class Engine {
public:
    ~Engine();
    Engine() = default;
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    bool initWindowed(GLFWwindow* window, const EngineConfig& cfg);
    bool initHeadless(const EngineConfig& cfg);
    void shutdown();

    // ---- scene ----
    Mesh* addMesh(const std::vector<Vertex>& verts, const std::vector<uint32_t>& indices,
                  vk::ImageView texView, vk::Sampler texSampler);
    void setLight(glm::vec3 dirTowardLight, glm::vec3 color, glm::vec3 ambient);

    Camera& camera() { return camera_; }
    VulkanContext& ctx() { return ctx_; }
    uint32_t width() const { return cfg_.width; }
    uint32_t height() const { return cfg_.height; }

    vk::ImageView defaultTextureView() const { return defaultTexView_; }
    vk::Sampler defaultSampler() const { return defaultSampler_; }

    // Procedural checkerboard texture (great for showing ground perspective).
    bool makeCheckerTexture(uint32_t cells, vk::ImageView& outView, vk::Sampler& outSampler,
                            glm::vec3 a = glm::vec3(0.9f),
                            glm::vec3 b = glm::vec3(0.25f, 0.3f, 0.35f));

    // ---- rendering ----
    void renderWindowedFrame();
    // Renders one frame offscreen and leaves RGBA8 pixels in headlessPixels().
    void renderHeadlessFrame();
    const std::vector<uint8_t>& headlessPixels() const { return headlessPixels_; }

private:
    void createDescriptorLayouts();
    void createDescriptorPool();
    void createSceneResources();
    void createDefaultTexture();
    bool createTexture2D(uint32_t w, uint32_t h, vk::Format fmt, const void* data, size_t dataSize,
                         vk::SamplerAddressMode addr, vk::Filter mag, vk::Filter min,
                         vk::ImageView& outView, vk::Sampler& outSampler,
                         vk::Image& outImage, vk::DeviceMemory& outMem);
    void createDepthResources(uint32_t w, uint32_t h, vk::Format& outFormat);
    void createSwapchain();
    void createOffscreen();
    void createRenderPass(vk::Format colorFormat);
    void createGraphicsPipeline(vk::Format colorFormat, vk::Format depthFormat);
    void createFramebuffers(vk::Format colorFormat);
    void updateSceneUBO();
    void recordSceneDraws(vk::CommandBuffer cmd, vk::Extent2D extent);
    void recordCommandBuffer(vk::CommandBuffer cmd, vk::Framebuffer fb, vk::Extent2D extent);
    vk::Format findSupportedFormat(const std::vector<vk::Format>& candidates, vk::FormatFeatureFlags feats);
    void readbackOffscreen();

    VulkanContext ctx_;
    EngineConfig cfg_;
    Camera camera_;
    // Dynamic dispatch for extension functions (swapchain, surface caps).
    // Core calls use HPP's default dispatcher.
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

    // depth (shared)
    vk::Image depthImage_{};
    vk::DeviceMemory depthMemory_{};
    vk::ImageView depthView_{};
    uint32_t depthW_ = 0, depthH_ = 0;

    // windowed
    vk::SurfaceKHR surface_{};
    vk::SwapchainKHR swapchain_{};
    vk::Format swapchainFormat_{};
    vk::ColorSpaceKHR swapchainColorSpace_{};
    vk::Extent2D swapchainExtent_{0, 0};
    std::vector<vk::Image> swapchainImages_;
    std::vector<vk::ImageView> swapchainViews_;
    std::vector<vk::Framebuffer> swapchainFbs_;
    std::vector<vk::CommandBuffer> windowCmdBuffers_;
    std::vector<vk::Fence> inFlightFences_;
    vk::Semaphore imageAvailableSemaphore_{};
    vk::Semaphore presentSemaphore_{};
    uint32_t currentFrame_ = 0;
    uint32_t maxFramesInFlight_ = 2;

    // offscreen
    vk::Image offscreenColor_{};
    vk::DeviceMemory offscreenColorMem_{};
    vk::ImageView offscreenColorView_{};
    vk::Framebuffer offscreenFb_{};
    vk::Buffer readbackBuffer_{};
    vk::DeviceMemory readbackMem_{};
    std::vector<uint8_t> headlessPixels_;

    // default texture
    vk::Image defaultTexImage_{};
    vk::DeviceMemory defaultTexMem_{};
    vk::ImageView defaultTexView_{};
    vk::Sampler defaultSampler_{};

    std::vector<std::unique_ptr<Mesh>> meshes_;
    bool shutdownDone_ = false;
    glm::vec3 lightDir_ = glm::normalize(glm::vec3(0.4f, 0.85f, 0.35f));
    glm::vec3 lightColor_ = glm::vec3(1.0f, 0.98f, 0.94f);
    glm::vec3 ambient_ = glm::vec3(0.18f, 0.2f, 0.25f);
};

} // namespace vkeng