#include "VulkanContext.h"
#include <iostream>
#include <cstring>
#include <stdexcept>
#include <algorithm>

namespace vkeng {

namespace {
bool layerAvailable(const std::vector<vk::LayerProperties>& avail, const char* name) {
    for (const auto& l : avail)
        if (std::strcmp(l.layerName, name) == 0) return true;
    return false;
}
} // namespace

VulkanContext::~VulkanContext() { shutdown(); }

bool VulkanContext::createInstance(const ContextInit& ci) {
    try {
        auto layers = vk::enumerateInstanceLayerProperties();

        std::vector<const char*> extNames;
        for (auto& e : ci.extraInstanceExts) extNames.push_back(e);
        if (std::find(extNames.begin(), extNames.end(), VK_KHR_SURFACE_EXTENSION_NAME) == extNames.end())
            extNames.push_back(VK_KHR_SURFACE_EXTENSION_NAME);

        std::vector<const char*> layerNames;
        if (ci.requestValidation && layerAvailable(layers, "VK_LAYER_KHRONOS_validation"))
            layerNames.push_back("VK_LAYER_KHRONOS_validation");

        vk::ApplicationInfo appInfo{ci.appName, VK_MAKE_VERSION(1, 0, 0), nullptr, 0, VK_API_VERSION_1_2};
        vk::InstanceCreateInfo ici{};
        ici.setPApplicationInfo(&appInfo)
            .setPEnabledLayerNames(layerNames)
            .setPEnabledExtensionNames(extNames);

        instance = vk::createInstance(ici);
        std::cout << "[vkengine] Vulkan instance created"
                  << (layerNames.empty() ? " (no validation layer)" : " (validation on)") << "\n";
        return true;
    } catch (const std::exception& e) {
        std::cerr << "[vkengine] Vulkan error creating instance: " << e.what() << "\n";
        return false;
    }
}

bool VulkanContext::createDevice(const ContextInit& ci) {
    try {
        if (!pickPhysicalDevice()) {
            std::cerr << "[vkengine] no suitable physical device\n";
            return false;
        }
        createDeviceAndQueues(ci);
        return true;
    } catch (const std::exception& e) {
        std::cerr << "[vkengine] Vulkan error creating device: " << e.what() << "\n";
        return false;
    }
}

bool VulkanContext::init(const ContextInit& ci) {
    return createInstance(ci) && createDevice(ci);
}

bool VulkanContext::pickPhysicalDevice() {
    auto devices = instance.enumeratePhysicalDevices();
    if (devices.empty()) return false;

    vk::PhysicalDevice chosen = devices.front();
    for (auto d : devices) {
        auto p = d.getProperties();
        if (p.deviceType == vk::PhysicalDeviceType::eDiscreteGpu) { chosen = d; break; }
    }

    auto exts = chosen.enumerateDeviceExtensionProperties();
    bool swap = false;
    for (auto& e : exts)
        if (std::strcmp(e.extensionName, VK_KHR_SWAPCHAIN_EXTENSION_NAME) == 0) { swap = true; break; }
    if (!swap) {
        std::cerr << "[vkengine] selected device lacks VK_KHR_swapchain\n";
        return false;
    }

    physical = chosen;
    props = physical.getProperties();
    memProps = physical.getMemoryProperties();
    std::cout << "[vkengine] GPU: " << props.deviceName << "\n";
    return true;
}

void VulkanContext::createDeviceAndQueues(const ContextInit& ci) {
    headless = (ci.surface == VK_NULL_HANDLE);

    auto fams = physical.getQueueFamilyProperties(); // default dispatcher

    uint32_t gfx = UINT32_MAX;
    for (size_t i = 0; i < fams.size(); i++) {
        if (fams[i].queueFlags & vk::QueueFlagBits::eGraphics) { gfx = (uint32_t)i; break; }
    }
    if (gfx == UINT32_MAX)
        throw std::runtime_error("no graphics queue family");

    // Present family: prefer the graphics family if it can present; else find one.
    uint32_t pres = gfx;
    bool separate = false;
    if (!headless) {
        vk::detail::DispatchLoaderDynamic idd(instance, vkGetInstanceProcAddr);
        vk::Bool32 gfxCanPresent = VK_FALSE;
        // Result ignored on purpose: the out-param defaults to VK_FALSE, so a
        // failed query just means "this family cannot present".
        (void)physical.getSurfaceSupportKHR(gfx, ci.surface, &gfxCanPresent, idd);
        if (gfxCanPresent == VK_TRUE) {
            pres = gfx;
        } else {
            for (size_t i = 0; i < fams.size(); i++) {
                vk::Bool32 ok = VK_FALSE;
                (void)physical.getSurfaceSupportKHR((uint32_t)i, ci.surface, &ok, idd);
                if (ok == VK_TRUE) { pres = (uint32_t)i; break; }
            }
            separate = (pres != gfx);
        }
    }
    graphicsFamily = gfx;
    presentFamily = pres;
    presentQueueSeparate = separate;

    std::vector<vk::DeviceQueueCreateInfo> qci;
    float prio = 1.0f;
    {
        std::array<float, 1> p{prio};
        qci.push_back(vk::DeviceQueueCreateInfo{{}, graphicsFamily, 1, p.data()});
        if (presentQueueSeparate)
            qci.push_back(vk::DeviceQueueCreateInfo{{}, presentFamily, 1, p.data()});
    }

    std::vector<const char*> devExts{VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    vk::DeviceCreateInfo dci{};
    dci.setQueueCreateInfos(qci)
       .setPEnabledExtensionNames(devExts);

    device = physical.createDevice(dci);
    graphicsQueue = device.getQueue(graphicsFamily, 0);
    presentQueue = presentQueueSeparate ? device.getQueue(presentFamily, 0) : graphicsQueue;

    vk::CommandPoolCreateInfo pci{};
    pci.setQueueFamilyIndex(graphicsFamily)
       .setFlags(vk::CommandPoolCreateFlagBits::eResetCommandBuffer);
    commandPool = device.createCommandPool(pci);

    std::cout << "[vkengine] device ready (gfx family " << graphicsFamily
              << ", present " << presentFamily << (separate ? ", separate)" : ", shared)") << "\n";
}

void VulkanContext::shutdown() {
    if (!instance) return;
    if (device) {
        device.waitIdle();
        if (commandPool) device.destroyCommandPool(commandPool);
        device.destroy();
    }
    instance.destroy();
}

uint32_t VulkanContext::findMemoryType(uint32_t typeFilter, vk::MemoryPropertyFlags properties) const {
    for (uint32_t i = 0; i < memProps.memoryTypeCount; i++) {
        if ((typeFilter & (1u << i)) &&
            (memProps.memoryTypes[i].propertyFlags & properties) == properties)
            return i;
    }
    throw std::runtime_error("failed to find suitable memory type");
}

vk::DeviceMemory VulkanContext::getBufferMemory(vk::Buffer buf) const {
    for (const auto& entry : bufferMemory_) {
        if (entry.first == buf) return entry.second;
    }
    throw std::runtime_error("getBufferMemory: buffer not tracked");
}

vk::Buffer VulkanContext::createBuffer(vk::DeviceSize size, vk::BufferUsageFlags usage,
                                       vk::MemoryPropertyFlags memProps,
                                       const void* data, vk::DeviceSize dataSize) {
    vk::BufferCreateInfo bi{};
    bi.setSize(size).setUsage(usage).setSharingMode(vk::SharingMode::eExclusive);
    vk::Buffer buffer = device.createBuffer(bi);

    vk::MemoryRequirements req = device.getBufferMemoryRequirements(buffer);
    uint32_t memType = findMemoryType(req.memoryTypeBits, memProps);
    vk::MemoryAllocateInfo ai{};
    ai.setAllocationSize(req.size).setMemoryTypeIndex(memType);
    vk::DeviceMemory mem = device.allocateMemory(ai);
    device.bindBufferMemory(buffer, mem, 0);
    bufferMemory_.push_back({buffer, mem});

    if (data && dataSize > 0) {
        // Stage the upload in a host-visible buffer, then copy into place.
        vk::BufferCreateInfo sbi{};
        sbi.setSize(dataSize)
           .setUsage(vk::BufferUsageFlagBits::eTransferSrc)
           .setSharingMode(vk::SharingMode::eExclusive);
        vk::Buffer staging = device.createBuffer(sbi);
        vk::MemoryRequirements sreq = device.getBufferMemoryRequirements(staging);
        vk::MemoryAllocateInfo sai{};
        sai.setAllocationSize(sreq.size)
           .setMemoryTypeIndex(findMemoryType(sreq.memoryTypeBits,
               vk::MemoryPropertyFlagBits::eHostVisible | vk::MemoryPropertyFlagBits::eHostCoherent));
        vk::DeviceMemory smem = device.allocateMemory(sai);
        device.bindBufferMemory(staging, smem, 0);

        void* mapped = device.mapMemory(smem, 0, dataSize);
        std::memcpy(mapped, data, dataSize);
        device.unmapMemory(smem);

        copyBuffer(staging, buffer, dataSize);

        device.destroyBuffer(staging);
        device.freeMemory(smem);
    }
    return buffer;
}

void VulkanContext::destroyBuffer(vk::Buffer buf) {
    for (auto it = bufferMemory_.begin(); it != bufferMemory_.end(); ++it) {
        if (it->first == buf) { bufferMemory_.erase(it); break; }
    }
    device.destroyBuffer(buf);
}

void VulkanContext::copyBuffer(vk::Buffer src, vk::Buffer dst, vk::DeviceSize size) {
    vk::CommandBuffer cmd = device.allocateCommandBuffers(
        vk::CommandBufferAllocateInfo{commandPool, vk::CommandBufferLevel::ePrimary, 1})[0];
    cmd.begin(vk::CommandBufferBeginInfo{vk::CommandBufferUsageFlagBits::eOneTimeSubmit});
    cmd.copyBuffer(src, dst, vk::BufferCopy{0, 0, size});
    cmd.end();
    submitAndWait({cmd});
    device.freeCommandBuffers(commandPool, {cmd});
}

void VulkanContext::submitAndWait(const std::vector<vk::CommandBuffer>& cmdBuffers) {
    vk::Fence fence = device.createFence(vk::FenceCreateInfo{});
    vk::SubmitInfo si{};
    si.setCommandBuffers(cmdBuffers);
    graphicsQueue.submit(si, fence);
    if (device.waitForFences(fence, VK_TRUE, UINT64_MAX) != vk::Result::eSuccess)
        throw std::runtime_error("submitAndWait: fence wait failed");
    device.destroyFence(fence);
}

void VulkanContext::idle() {
    if (device) device.waitIdle();
}

} // namespace vkeng