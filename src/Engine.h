#pragma once
#include "Mesh.h"
#include "VulkanContext.h"
#include <array>
#include <deque>
#include <span>

namespace vkeng {
struct SceneUBO {
    glm::mat4 view, proj;
    glm::vec4 lightDir, lightColor, viewPos, ambient;
};
static_assert(sizeof(SceneUBO) == 192);
struct EngineConfig {
    uint32_t width = 2560, height = 1440;
};
struct Texture {
    Image image{};
    VkSampler sampler{};
    VkDescriptorSet set{};
    VkExtent2D extent{};
    uint32_t levels{};
    size_t offset{};
};

// Everything modified by the CPU while a previous submission can still run belongs here.
struct Frame {
    VkCommandBuffer cmd{};
    VkFence fence{};
    VkSemaphore acquired{};
    Buffer uniform{};
    VkDescriptorSet scene{};
    Image depth{}, msaa{};
};
struct Target {
    VkImage image{};
    VkImageView view{};
    VkSemaphore ready{}; // presentation completes per swapchain image
};

struct Geometry;
class Engine {
  public:
    Engine() = default;
    ~Engine();
    void init(SDL_Window *, EngineConfig);
    void setShaderDirectory(std::string path) { shaderDir = std::move(path); }
    Texture *defaultTexture() { return &textures.front(); }
    Texture *loadTextureFile(const std::string &);
    Texture *makeCheckerTexture(uint32_t cells);
    Mesh *addMesh(std::span<const Vertex>, std::span<const uint32_t>, Texture *);
    Mesh *addModel(const Geometry &model);
    Mesh *instance(const Mesh &);
    void setLight(glm::vec3, glm::vec3, glm::vec3);
    Camera &camera() { return cam; }
    uint32_t width() const { return extent.width; }
    uint32_t height() const { return extent.height; }
    void beginUI(float dt);
    void render();
    void resize() { resized = true; }
    std::span<const uint8_t> pixels() const;

  private:
    VulkanContext vk;
    SDL_Window *window{};
    Camera cam;
    SceneUBO scene{};
    VkExtent2D extent{};
    VkFormat format = VK_FORMAT_B8G8R8A8_UNORM;
    VkSwapchainKHR swapchain{};
    std::vector<Target> targets;
    std::array<Frame, 2> frames{};
    uint32_t frameIndex = 0;
    Image offscreen{};
    Buffer readback{}, staging{};
    struct Batch {
        Buffer geometry{};
        VkDeviceSize indexOffset{};
    };
    std::deque<Batch> batches;
    size_t uploadedTextures{};
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    std::vector<uint8_t> rgba;
    std::deque<Texture> textures;
    std::deque<Mesh> meshes;
    VkDescriptorPool descriptors{};
    VkDescriptorSetLayout layouts[2]{};
    VkPipelineLayout pipelineLayout{};
    VkPipeline pipeline{};
    std::string shaderDir;
    bool resized = false, ui = false, platformUI = false, uiStarted = false;
    void createTargets();
    void releaseTargets();
    void createPipeline();
    void initUI();
    void upload();
    Texture *texture(uint32_t, uint32_t, const uint8_t *, bool repeat = false);
    VkDescriptorSet descriptor(unsigned);
    void record(Frame &, Target &);
};
} // namespace vkeng
