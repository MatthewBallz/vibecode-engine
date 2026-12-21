#pragma once
#include <vulkan/vulkan.h>
#include <cstdint>
#include <stdexcept>
#include <string>
struct SDL_Window;

namespace vkeng {
inline void check(VkResult result, const char *operation) {
    if (result != VK_SUCCESS)
        throw std::runtime_error(std::string(operation) + " failed, VkResult " + std::to_string(result));
}
#define VK_CHECK(call) ::vkeng::check((call), #call)

struct Buffer {
    VkBuffer handle{};
    VkDeviceMemory memory{};
    void *mapped{};
};
struct Image {
    VkImage handle{};
    VkDeviceMemory memory{};
    VkImageView view{};
};
struct VulkanContext {
    VkInstance instance{};
    VkPhysicalDevice physical{};
    VkDevice device{};
    VkSurfaceKHR surface{};
    uint32_t graphicsFamily{}, presentFamily{};
    VkQueue queue{}, present{};
    VkPhysicalDeviceMemoryProperties memory{};
    VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT;
    VkFormat depth{};
    VkCommandPool pool{};
    VulkanContext() = default;
    VulkanContext(const VulkanContext &) = delete;
    VulkanContext &operator=(const VulkanContext &) = delete;
    ~VulkanContext();
    void init(SDL_Window *window);
    void buffer(Buffer &, VkDeviceSize, VkBufferUsageFlags, bool host = false) const;
    void image(Image &, VkExtent2D, VkFormat, VkImageUsageFlags,
               VkSampleCountFlagBits = VK_SAMPLE_COUNT_1_BIT, uint32_t levels = 1) const;
    VkImageView view(VkImage, VkFormat, VkImageAspectFlags, uint32_t levels = 1) const;
    void release(Buffer &) const;
    void release(Image &) const;
    VkCommandBuffer command() const;

  private:
    VkDeviceMemory allocate(VkMemoryRequirements, VkMemoryPropertyFlags) const;
};
void transition(VkCommandBuffer, VkImage, VkImageLayout, VkImageLayout, VkPipelineStageFlags2, VkAccessFlags2,
                VkPipelineStageFlags2, VkAccessFlags2, VkImageAspectFlags = VK_IMAGE_ASPECT_COLOR_BIT,
                uint32_t base = 0, uint32_t levels = 1);
} // namespace vkeng
