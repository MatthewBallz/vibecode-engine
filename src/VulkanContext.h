#pragma once
#include <vulkan/vulkan.hpp>
#include <vector>
#include <string>
#include <utility>
#include <cstdint>

namespace vkeng {

struct ContextInit {
    const char* appName = "vkengine";
    vk::SurfaceKHR surface = VK_NULL_HANDLE;    // VK_NULL_HANDLE for headless
    std::vector<const char*> extraInstanceExts; // e.g. from glfwGetRequiredInstanceExtensions
    bool requestValidation = true;              // enabled only if the layer is present
};

// Owns instance, physical/logical device, queues, command pool, and provides
// buffer/memory helpers. RAII: destructor shuts everything down.
class VulkanContext {
public:
    ~VulkanContext();
    VulkanContext() = default;
    VulkanContext(const VulkanContext&) = delete;
    VulkanContext& operator=(const VulkanContext&) = delete;

    // Convenience: create instance then device. Windowed users normally call
    // createInstance(), create their surface, then createDevice() so the
    // present-queue family can be chosen from the surface's capabilities.
    bool init(const ContextInit& init);
    bool createInstance(const ContextInit& init);
    bool createDevice(const ContextInit& init);
    void shutdown();

    vk::Instance instance{};
    vk::PhysicalDevice physical{};
    vk::PhysicalDeviceProperties props{};
    vk::PhysicalDeviceMemoryProperties memProps{};
    vk::Device device{};
    vk::Queue graphicsQueue{};
    vk::Queue presentQueue{};
    uint32_t graphicsFamily = UINT32_MAX;
    uint32_t presentFamily = UINT32_MAX;
    bool presentQueueSeparate = false;
    vk::CommandPool commandPool{};
    bool headless = false;

    uint32_t findMemoryType(uint32_t typeFilter, vk::MemoryPropertyFlags properties) const;

    // Vulkan has no "query bound memory" API, so buffers created here track their
    // DeviceMemory in a map for later unmap/free.
    vk::DeviceMemory getBufferMemory(vk::Buffer buf) const;

    // Create a buffer; if `data` is non-null it is uploaded via a staging copy.
    vk::Buffer createBuffer(vk::DeviceSize size, vk::BufferUsageFlags usage,
                            vk::MemoryPropertyFlags memProps,
                            const void* data = nullptr, vk::DeviceSize dataSize = 0);

    // Destroy a buffer created here and drop its memory-tracking entry, so a
    // recycled VkBuffer handle can never resolve to freed DeviceMemory.
    void destroyBuffer(vk::Buffer buf);

    void copyBuffer(vk::Buffer src, vk::Buffer dst, vk::DeviceSize size);
    void submitAndWait(const std::vector<vk::CommandBuffer>& cmdBuffers);
    void idle();

private:
    bool pickPhysicalDevice();
    void createDeviceAndQueues(const ContextInit& init);
    std::vector<std::pair<vk::Buffer, vk::DeviceMemory>> bufferMemory_;
};

} // namespace vkeng