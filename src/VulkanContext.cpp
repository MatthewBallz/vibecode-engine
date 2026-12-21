#include "VulkanContext.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <vector>
#include <array>
#include <cstring>
#include <iostream>

namespace vkeng {
VulkanContext::~VulkanContext() {
    if (device) {
        vkDestroyCommandPool(device, pool, nullptr);
        vkDestroyDevice(device, nullptr);
    }
    if (surface)
        SDL_Vulkan_DestroySurface(instance, surface, nullptr);
    if (instance)
        vkDestroyInstance(instance, nullptr);
}

void VulkanContext::init(SDL_Window *window) {
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "vkengine";
    app.apiVersion = VK_API_VERSION_1_3;
    VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ci.pApplicationInfo = &app;
    if (window) {
        ci.ppEnabledExtensionNames = SDL_Vulkan_GetInstanceExtensions(&ci.enabledExtensionCount);
        if (!ci.ppEnabledExtensionNames)
            throw std::runtime_error(SDL_GetError());
    }
    VK_CHECK(vkCreateInstance(&ci, nullptr, &instance));
    if (window && !SDL_Vulkan_CreateSurface(window, instance, nullptr, &surface))
        throw std::runtime_error(SDL_GetError());
    uint32_t count = 0;
    VK_CHECK(vkEnumeratePhysicalDevices(instance, &count, nullptr));
    std::vector<VkPhysicalDevice> devices(count);
    VK_CHECK(vkEnumeratePhysicalDevices(instance, &count, devices.data()));
    int best = -1;
    VkPhysicalDeviceProperties props{};
    const char *extension = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
    for (auto gpu : devices) {
        VkPhysicalDeviceProperties p;
        vkGetPhysicalDeviceProperties(gpu, &p);
        if (p.apiVersion < VK_API_VERSION_1_3)
            continue;
        VkPhysicalDeviceVulkan13Features f{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &f};
        vkGetPhysicalDeviceFeatures2(gpu, &features);
        if (!f.dynamicRendering || !f.synchronization2)
            continue;
        if (surface) {
            uint32_t n = 0;
            VK_CHECK(vkEnumerateDeviceExtensionProperties(gpu, nullptr, &n, nullptr));
            std::vector<VkExtensionProperties> ex(n);
            VK_CHECK(vkEnumerateDeviceExtensionProperties(gpu, nullptr, &n, ex.data()));
            bool swap = false;
            for (auto &e : ex)
                if (!std::strcmp(e.extensionName, extension))
                    swap = true;
            if (!swap)
                continue;
        }
        uint32_t n = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(gpu, &n, nullptr);
        std::vector<VkQueueFamilyProperties> families(n);
        vkGetPhysicalDeviceQueueFamilyProperties(gpu, &n, families.data());
        uint32_t gfx = n, show = n;
        for (uint32_t i = 0; i < n; ++i) {
            bool graphics = families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT;
            VkBool32 supported = VK_TRUE;
            if (surface)
                VK_CHECK(vkGetPhysicalDeviceSurfaceSupportKHR(gpu, i, surface, &supported));
            if (graphics && supported) {
                gfx = show = i;
                break;
            }
            if (graphics)
                gfx = i;
            if (supported)
                show = i;
        }
        if (gfx == n || show == n)
            continue;
        int score = (p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU     ? 4
                     : p.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 2
                                                                              : 0) +
                    (gfx == show);
        if (score > best) {
            best = score;
            physical = gpu;
            props = p;
            graphicsFamily = gfx;
            presentFamily = show;
        }
    }
    if (!physical)
        throw std::runtime_error(
            "Need Vulkan 1.3, dynamic rendering, synchronization2 and compatible queues");
    vkGetPhysicalDeviceMemoryProperties(physical, &memory);
    float priority = 1;
    VkDeviceQueueCreateInfo queues[2]{};
    for (int i = 0; i < 2; ++i) {
        queues[i].sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
        queues[i].queueFamilyIndex = i ? presentFamily : graphicsFamily;
        queues[i].queueCount = 1;
        queues[i].pQueuePriorities = &priority;
    }
    VkPhysicalDeviceVulkan13Features f{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    f.dynamicRendering = f.synchronization2 = VK_TRUE;
    VkDeviceCreateInfo info{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &f};
    info.queueCreateInfoCount = graphicsFamily == presentFamily ? 1 : 2;
    info.pQueueCreateInfos = queues;
    if (surface) {
        info.enabledExtensionCount = 1;
        info.ppEnabledExtensionNames = &extension;
    }
    VK_CHECK(vkCreateDevice(physical, &info, nullptr, &device));
    vkGetDeviceQueue(device, graphicsFamily, 0, &queue);
    vkGetDeviceQueue(device, presentFamily, 0, &present);
    auto mask = props.limits.framebufferColorSampleCounts & props.limits.framebufferDepthSampleCounts;
    samples = (mask & VK_SAMPLE_COUNT_4_BIT)   ? VK_SAMPLE_COUNT_4_BIT
              : (mask & VK_SAMPLE_COUNT_2_BIT) ? VK_SAMPLE_COUNT_2_BIT
                                               : VK_SAMPLE_COUNT_1_BIT;
    for (auto fmt : {VK_FORMAT_D32_SFLOAT, VK_FORMAT_D16_UNORM}) {
        VkFormatProperties fp;
        vkGetPhysicalDeviceFormatProperties(physical, fmt, &fp);
        if (fp.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) {
            depth = fmt;
            break;
        }
    }
    if (!depth)
        throw std::runtime_error("No supported depth format");
    VkCommandPoolCreateInfo pc{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pc.queueFamilyIndex = graphicsFamily;
    pc.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    VK_CHECK(vkCreateCommandPool(device, &pc, nullptr, &pool));
    std::cout << "[vkengine] " << props.deviceName << " | Vulkan 1.3 | MSAA " << samples << "x\n";
}
VkDeviceMemory VulkanContext::allocate(VkMemoryRequirements r, VkMemoryPropertyFlags flags) const {
    for (uint32_t i = 0; i < memory.memoryTypeCount; i++) {
        if ((r.memoryTypeBits & (1u << i)) && (memory.memoryTypes[i].propertyFlags & flags) == flags) {
            VkMemoryAllocateInfo a{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
            a.allocationSize = r.size;
            a.memoryTypeIndex = i;
            VkDeviceMemory m;
            VK_CHECK(vkAllocateMemory(device, &a, nullptr, &m));
            return m;
        }
    }
    throw std::runtime_error("No compatible Vulkan memory type");
}
void VulkanContext::buffer(Buffer &b, VkDeviceSize bytes, VkBufferUsageFlags usage, bool host) const {
    VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    info.size = bytes;
    info.usage = usage;
    VK_CHECK(vkCreateBuffer(device, &info, nullptr, &b.handle));
    VkMemoryRequirements r;
    vkGetBufferMemoryRequirements(device, b.handle, &r);
    b.memory = allocate(r, host ? VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT
                                : VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    VK_CHECK(vkBindBufferMemory(device, b.handle, b.memory, 0));
    if (host)
        VK_CHECK(vkMapMemory(device, b.memory, 0, bytes, 0, &b.mapped));
}
VkImageView VulkanContext::view(VkImage handle, VkFormat format, VkImageAspectFlags aspect,
                                uint32_t levels) const {
    VkImageViewCreateInfo i{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    i.image = handle;
    i.viewType = VK_IMAGE_VIEW_TYPE_2D;
    i.format = format;
    i.subresourceRange = {aspect, 0, levels, 0, 1};
    VkImageView result;
    VK_CHECK(vkCreateImageView(device, &i, nullptr, &result));
    return result;
}
void VulkanContext::image(Image &dst, VkExtent2D extent, VkFormat fmt, VkImageUsageFlags usage,
                          VkSampleCountFlagBits ms, uint32_t levels) const {
    VkImageCreateInfo i{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    i.imageType = VK_IMAGE_TYPE_2D;
    i.extent = {extent.width, extent.height, 1};
    i.mipLevels = levels;
    i.arrayLayers = 1;
    i.samples = ms;
    i.format = fmt;
    i.usage = usage;
    VK_CHECK(vkCreateImage(device, &i, nullptr, &dst.handle));
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(device, dst.handle, &req);
    dst.memory = allocate(req, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    VK_CHECK(vkBindImageMemory(device, dst.handle, dst.memory, 0));
    dst.view = view(dst.handle, fmt,
                    usage & VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT ? VK_IMAGE_ASPECT_DEPTH_BIT
                                                                        : VK_IMAGE_ASPECT_COLOR_BIT,
                    levels);
}
void VulkanContext::release(Buffer &b) const {
    if (b.mapped)
        vkUnmapMemory(device, b.memory);
    vkDestroyBuffer(device, b.handle, nullptr);
    vkFreeMemory(device, b.memory, nullptr);
    b = {};
}
void VulkanContext::release(Image &i) const {
    vkDestroyImageView(device, i.view, nullptr);
    vkDestroyImage(device, i.handle, nullptr);
    vkFreeMemory(device, i.memory, nullptr);
    i = {};
}
VkCommandBuffer VulkanContext::command() const {
    VkCommandBufferAllocateInfo info{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    info.commandPool = pool;
    info.commandBufferCount = 1;
    VkCommandBuffer cmd;
    VK_CHECK(vkAllocateCommandBuffers(device, &info, &cmd));
    return cmd;
}
void transition(VkCommandBuffer cmd, VkImage image, VkImageLayout oldLayout, VkImageLayout newLayout,
                VkPipelineStageFlags2 src, VkAccessFlags2 from, VkPipelineStageFlags2 dst, VkAccessFlags2 to,
                VkImageAspectFlags aspect, uint32_t base, uint32_t levels) {
    VkImageMemoryBarrier2 b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    b.srcStageMask = src;
    b.srcAccessMask = from;
    b.dstStageMask = dst;
    b.dstAccessMask = to;
    b.oldLayout = oldLayout;
    b.newLayout = newLayout;
    b.image = image;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.subresourceRange = {aspect, base, levels, 0, 1};
    VkDependencyInfo d{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    d.imageMemoryBarrierCount = 1;
    d.pImageMemoryBarriers = &b;
    vkCmdPipelineBarrier2(cmd, &d);
}
} // namespace vkeng
