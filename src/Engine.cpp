#include "Engine.h"
#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_impl_vulkan.h>
#include <imgui_impl_sdl3.h>
#include <fstream>
#include <cmath>
#include <cstring>
#include <iostream>

namespace vkeng {
constexpr auto both = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
constexpr auto colorStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
constexpr auto colorWrite = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
constexpr auto colorLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
constexpr auto bgra = VK_FORMAT_B8G8R8A8_UNORM;

Engine::~Engine() {
    auto d = vk.device;
    if (!d)
        return;
    vkDeviceWaitIdle(d);
    if (ui)
        ImGui_ImplVulkan_Shutdown();
    if (platformUI)
        ImGui_ImplSDL3_Shutdown();
    if (uiStarted)
        ImGui::DestroyContext();
    releaseTargets();
    vkDestroyPipeline(d, pipeline, nullptr);
    vkDestroyPipelineLayout(d, pipelineLayout, nullptr);
    vkDestroyDescriptorPool(d, descriptors, nullptr);
    for (auto l : layouts)
        vkDestroyDescriptorSetLayout(d, l, nullptr);
    for (auto &f : frames) {
        vkDestroyFence(d, f.fence, nullptr);
        vkDestroySemaphore(d, f.acquired, nullptr);
        vk.release(f.uniform);
    }
    for (auto &t : textures) {
        vkDestroySampler(d, t.sampler, nullptr);
        vk.release(t.image);
    }
    for (auto &b : batches)
        vk.release(b.geometry);
    vk.release(staging);
}
void Engine::releaseTargets() {
    for (auto &f : frames) {
        vk.release(f.depth);
        vk.release(f.msaa);
    }
    if (window) {
        for (auto &t : targets) {
            vkDestroySemaphore(vk.device, t.ready, nullptr);
            vkDestroyImageView(vk.device, t.view, nullptr);
        }
        vkDestroySwapchainKHR(vk.device, swapchain, nullptr);
        swapchain = {};
    } else {
        vk.release(offscreen);
        vk.release(readback);
    }
    targets.clear();
}
VkDescriptorSet Engine::descriptor(unsigned index) {
    VkDescriptorSetAllocateInfo alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    alloc.descriptorPool = descriptors;
    alloc.descriptorSetCount = 1;
    alloc.pSetLayouts = &layouts[index];
    VkDescriptorSet set;
    VK_CHECK(vkAllocateDescriptorSets(vk.device, &alloc, &set));
    return set;
}
void Engine::init(SDL_Window *w, EngineConfig cfg) {
    if (vk.instance)
        throw std::logic_error("Engine already initialized");
    window = w;
    extent = {cfg.width, cfg.height};
    if (shaderDir.empty())
        shaderDir = VKENGINE_SHADER_DIR;
    vk.init(window);
    auto d = vk.device;
    VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 2},
                                    {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 64}};
    VkDescriptorPoolCreateInfo pool{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pool.maxSets = 66;
    pool.poolSizeCount = 2;
    pool.pPoolSizes = sizes;
    VK_CHECK(vkCreateDescriptorPool(d, &pool, nullptr, &descriptors));
    for (unsigned i = 0; i < 2; i++) {
        VkDescriptorSetLayoutBinding b{0, sizes[i].type, 1,
                                       VkShaderStageFlags(i ? VK_SHADER_STAGE_FRAGMENT_BIT : both), nullptr};
        VkDescriptorSetLayoutCreateInfo l{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        l.bindingCount = 1;
        l.pBindings = &b;
        VK_CHECK(vkCreateDescriptorSetLayout(d, &l, nullptr, &layouts[i]));
    }
    VkPushConstantRange range{both, 0, sizeof(DrawData)};
    VkPipelineLayoutCreateInfo l{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    l.setLayoutCount = 2;
    l.pSetLayouts = layouts;
    l.pushConstantRangeCount = 1;
    l.pPushConstantRanges = &range;
    VK_CHECK(vkCreatePipelineLayout(d, &l, nullptr, &pipelineLayout));
    for (auto &f : frames) {
        VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        fence.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        VK_CHECK(vkCreateFence(d, &fence, nullptr, &f.fence));
        if (window) {
            VkSemaphoreCreateInfo sem{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
            VK_CHECK(vkCreateSemaphore(d, &sem, nullptr, &f.acquired));
        }
        f.cmd = vk.command();
        vk.buffer(f.uniform, sizeof(SceneUBO), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, true);
        f.scene = descriptor(0);
        VkDescriptorBufferInfo b{f.uniform.handle, 0, sizeof(SceneUBO)};
        VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.dstSet = f.scene;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        write.pBufferInfo = &b;
        vkUpdateDescriptorSets(d, 1, &write, 0, nullptr);
        if (!window)
            break;
    }
    const uint8_t white[] = {255, 255, 255, 255};
    texture(1, 1, white);
    createTargets();
}
void Engine::createTargets() {
    auto d = vk.device;
    auto old = format;
    if (!window) {
        vk.image(offscreen, extent, format,
                 VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
        vk.buffer(readback, VkDeviceSize(extent.width) * extent.height * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                  true);
        targets.push_back({offscreen.handle, offscreen.view});
    } else {
        VkSurfaceCapabilitiesKHR caps;
        VK_CHECK(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(vk.physical, vk.surface, &caps));
        uint32_t n = 0;
        VK_CHECK(vkGetPhysicalDeviceSurfaceFormatsKHR(vk.physical, vk.surface, &n, nullptr));
        std::vector<VkSurfaceFormatKHR> formats(n);
        VK_CHECK(vkGetPhysicalDeviceSurfaceFormatsKHR(vk.physical, vk.surface, &n, formats.data()));
        format = VK_FORMAT_UNDEFINED;
        for (auto preferred :
             {bgra, VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_B8G8R8A8_SRGB, VK_FORMAT_R8G8B8A8_SRGB}) {
            for (auto f : formats)
                if ((f.format == preferred || f.format == VK_FORMAT_UNDEFINED) &&
                    f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR)
                    format = preferred;
            if (format)
                break;
        }
        if (!format)
            throw std::runtime_error("No compatible SDR surface");
        extent = caps.currentExtent;
        if (extent.width == UINT32_MAX) {
            int w, h;
            if (!SDL_GetWindowSizeInPixels(window, &w, &h))
                throw std::runtime_error(SDL_GetError());
            extent = {std::clamp(uint32_t(w), caps.minImageExtent.width, caps.maxImageExtent.width),
                      std::clamp(uint32_t(h), caps.minImageExtent.height, caps.maxImageExtent.height)};
        }
        VkSwapchainCreateInfoKHR c{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
        c.surface = vk.surface;
        c.minImageCount = std::max(2u, caps.minImageCount + 1);
        if (caps.maxImageCount)
            c.minImageCount = std::min(c.minImageCount, caps.maxImageCount);
        c.imageFormat = format;
        c.imageColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
        c.imageExtent = extent;
        c.imageArrayLayers = 1;
        c.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        const uint32_t families[] = {vk.graphicsFamily, vk.presentFamily};
        if (families[0] != families[1]) {
            c.imageSharingMode = VK_SHARING_MODE_CONCURRENT;
            c.queueFamilyIndexCount = 2;
            c.pQueueFamilyIndices = families;
        }
        c.preTransform = caps.currentTransform;
        c.compositeAlpha =
            VkCompositeAlphaFlagBitsKHR(caps.supportedCompositeAlpha & (~caps.supportedCompositeAlpha + 1u));
        c.presentMode = VK_PRESENT_MODE_FIFO_KHR;
        c.clipped = VK_TRUE;
        VK_CHECK(vkCreateSwapchainKHR(d, &c, nullptr, &swapchain));
        VK_CHECK(vkGetSwapchainImagesKHR(d, swapchain, &n, nullptr));
        std::vector<VkImage> images(n);
        VK_CHECK(vkGetSwapchainImagesKHR(d, swapchain, &n, images.data()));
        for (auto image : images) {
            auto &t = targets.emplace_back();
            t.image = image;
            t.view = vk.view(image, format, VK_IMAGE_ASPECT_COLOR_BIT);
            VkSemaphoreCreateInfo s{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
            VK_CHECK(vkCreateSemaphore(d, &s, nullptr, &t.ready));
        }
    }
    for (auto &f : frames) {
        vk.image(f.depth, extent, vk.depth, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, vk.samples);
        if (vk.samples != VK_SAMPLE_COUNT_1_BIT)
            vk.image(f.msaa, extent, format,
                     VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT,
                     vk.samples);
        if (!window)
            break;
    }
    if (!pipeline || old != format) {
        if (ui) {
            ImGui_ImplVulkan_Shutdown();
            ui = false;
        }
        vkDestroyPipeline(d, pipeline, nullptr);
        pipeline = {};
        createPipeline();
    }
}
namespace {
struct Shader {
    VkDevice d;
    VkShaderModule handle{};
    Shader(VkDevice device, const std::string &path) : d(device) {
        std::ifstream in(path, std::ios::binary | std::ios::ate);
        auto n = in.tellg();
        if (n <= 0 || n % 4 || n > 16 * 1024 * 1024)
            throw std::runtime_error("Invalid or missing shader " + path);
        std::vector<uint32_t> words(size_t(n) / 4);
        in.seekg(0);
        if (!in.read(reinterpret_cast<char *>(words.data()), n))
            throw std::runtime_error("Short shader " + path);
        VkShaderModuleCreateInfo ci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        ci.codeSize = n;
        ci.pCode = words.data();
        VK_CHECK(vkCreateShaderModule(d, &ci, nullptr, &handle));
    }
    ~Shader() { vkDestroyShaderModule(d, handle, nullptr); }
};
} // namespace
void Engine::createPipeline() {
    Shader vertex(vk.device, shaderDir + "/mesh.vert.spv"), fragment(vk.device, shaderDir + "/mesh.frag.spv");
    VkBool32 srgb = format == VK_FORMAT_B8G8R8A8_SRGB || format == VK_FORMAT_R8G8B8A8_SRGB;
    VkSpecializationMapEntry entry{0, 0, sizeof(srgb)};
    VkSpecializationInfo spec{1, &entry, sizeof(srgb), &srgb};
    VkPipelineShaderStageCreateInfo stages[] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr,
                                                 0, VK_SHADER_STAGE_VERTEX_BIT, vertex.handle, "main"},
                                                {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr,
                                                 0, VK_SHADER_STAGE_FRAGMENT_BIT, fragment.handle, "main",
                                                 &spec}};
    VkVertexInputBindingDescription binding{0, sizeof(Vertex), VK_VERTEX_INPUT_RATE_VERTEX};
    VkVertexInputAttributeDescription attrs[] = {{0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, pos)},
                                                 {1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, normal)},
                                                 {2, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(Vertex, uv)},
                                                 {3, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, tint)}};
    VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    vi.vertexBindingDescriptionCount = 1;
    vi.pVertexBindingDescriptions = &binding;
    vi.vertexAttributeDescriptionCount = 4;
    vi.pVertexAttributeDescriptions = attrs;
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.lineWidth = 1;
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE; // two-sided fur and stage faces
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = vk.samples;
    VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    ds.depthTestEnable = ds.depthWriteEnable = VK_TRUE;
    ds.depthCompareOp = VK_COMPARE_OP_LESS;
    VkPipelineColorBlendAttachmentState color{};
    color.colorWriteMask = 0xf;
    VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    blend.attachmentCount = 1;
    blend.pAttachments = &color;
    VkDynamicState states[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynamic.dynamicStateCount = 2;
    dynamic.pDynamicStates = states;
    VkPipelineRenderingCreateInfo render{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    render.colorAttachmentCount = 1;
    render.pColorAttachmentFormats = &format;
    render.depthAttachmentFormat = vk.depth;
    VkGraphicsPipelineCreateInfo p{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, &render};
    p.stageCount = 2;
    p.pStages = stages;
    p.layout = pipelineLayout;
    p.pVertexInputState = &vi;
    p.pInputAssemblyState = &ia;
    p.pViewportState = &vp;
    p.pRasterizationState = &rs;
    p.pMultisampleState = &ms;
    p.pDepthStencilState = &ds;
    p.pColorBlendState = &blend;
    p.pDynamicState = &dynamic;
    VK_CHECK(vkCreateGraphicsPipelines(vk.device, VK_NULL_HANDLE, 1, &p, nullptr, &pipeline));
}

void Engine::setLight(glm::vec3 direction, glm::vec3 color, glm::vec3 ambient) {
    scene.lightDir = glm::vec4(glm::normalize(direction), 0);
    scene.lightColor = glm::vec4(color, 0);
    scene.ambient = glm::vec4(ambient, 0);
}
void Engine::initUI() {
    if (!uiStarted) {
        IMGUI_CHECKVERSION();
        ImGui::CreateContext();
        uiStarted = true;
        auto &io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.LogFilename = nullptr;
        if (window) {
            if (!ImGui_ImplSDL3_InitForVulkan(window))
                throw std::runtime_error("ImGui SDL3 init failed");
            platformUI = true;
        }
    }
    ImGui_ImplVulkan_InitInfo info{};
    info.ApiVersion = VK_API_VERSION_1_3;
    info.Instance = vk.instance;
    info.Device = vk.device;
    info.PhysicalDevice = vk.physical;
    info.QueueFamily = vk.graphicsFamily;
    info.Queue = vk.queue;
    info.DescriptorPoolSize = 32;
    info.MinImageCount = info.ImageCount = 2;
    info.UseDynamicRendering = true;
    auto &p = info.PipelineInfoMain.PipelineRenderingCreateInfo;
    p.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    p.colorAttachmentCount = 1;
    p.pColorAttachmentFormats = &format;
    info.CheckVkResultFn = [](VkResult r) { check(r, "ImGui Vulkan"); };
    if (!ImGui_ImplVulkan_Init(&info))
        throw std::runtime_error("ImGui Vulkan init failed");
    ui = true;
}
void Engine::beginUI(float dt) {
    if (!ui)
        initUI();
    ImGui_ImplVulkan_NewFrame();
    if (window)
        ImGui_ImplSDL3_NewFrame();
    else {
        auto &io = ImGui::GetIO();
        io.DisplaySize = {float(extent.width), float(extent.height)};
        io.DeltaTime = std::max(dt, .0001f);
    }
    ImGui::NewFrame();
}

// An object is outside if all eight corners fail the same Vulkan clip plane.
static bool outside(const Bounds &b, const glm::mat4 &m) {
    unsigned shared = 63;
    for (unsigned i = 0; i < 8; i++) {
        auto p = m * glm::vec4(i & 1 ? b.hi.x : b.lo.x, i & 2 ? b.hi.y : b.lo.y, i & 4 ? b.hi.z : b.lo.z, 1);
        shared &= (p.x < -p.w) | ((p.x > p.w) << 1) | ((p.y < -p.w) << 2) | ((p.y > p.w) << 3) |
                  ((p.z < 0) << 4) | ((p.z > p.w) << 5);
        if (!shared)
            return false;
    }
    return true;
}
void Engine::record(Frame &f, Target &target) {
    scene.view = cam.viewMatrix();
    scene.proj = cam.projectionMatrix(float(extent.width) / extent.height);
    scene.viewPos = glm::vec4(cam.eyePosition(), 0);
    std::memcpy(f.uniform.mapped, &scene, sizeof(scene));
    auto cmd = f.cmd;
    VK_CHECK(vkResetCommandBuffer(cmd, 0));
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VK_CHECK(vkBeginCommandBuffer(cmd, &begin));
    // The first transition must wait at the same stage as the acquire semaphore.
    transition(cmd, target.image, VK_IMAGE_LAYOUT_UNDEFINED, colorLayout, colorStage, 0, colorStage,
               colorWrite);
    if (f.msaa.handle)
        transition(cmd, f.msaa.handle, VK_IMAGE_LAYOUT_UNDEFINED, colorLayout, 0, 0, colorStage, colorWrite);
    transition(cmd, f.depth.handle, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL, 0, 0,
               VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
               VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT,
               VK_IMAGE_ASPECT_DEPTH_BIT);
    VkRenderingAttachmentInfo color{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    color.imageLayout = colorLayout;
    color.imageView = target.view;
    color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    color.clearValue.color = {{.13f, .16f, .22f, 1}};
    if (f.msaa.handle) {
        color.imageView = f.msaa.view;
        color.resolveImageView = target.view;
        color.resolveImageLayout = colorLayout;
        color.resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT;
        color.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    }
    VkRenderingAttachmentInfo depth{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    depth.imageView = f.depth.view;
    depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    depth.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    depth.clearValue.depthStencil = {1, 0};
    VkRenderingInfo render{VK_STRUCTURE_TYPE_RENDERING_INFO};
    render.layerCount = 1;
    render.renderArea.extent = extent;
    render.colorAttachmentCount = 1;
    render.pColorAttachments = &color;
    render.pDepthAttachment = &depth;
    vkCmdBeginRendering(cmd, &render);
    VkViewport vp{0, 0, float(extent.width), float(extent.height), 0, 1};
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &render.renderArea);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout, 0, 1, &f.scene, 0, nullptr);
    VkDeviceSize offset = 0;
    size_t bound = SIZE_MAX;
    Texture *last = nullptr;
    auto clip = scene.proj * scene.view;
    for (auto &m : meshes) {
        if (!m.visible || outside(m.box, clip * m.draw.model))
            continue;
        if (bound != m.batch) {
            auto &batch = batches.at(m.batch);
            vkCmdBindVertexBuffers(cmd, 0, 1, &batch.geometry.handle, &offset);
            vkCmdBindIndexBuffer(cmd, batch.geometry.handle, batch.indexOffset, VK_INDEX_TYPE_UINT32);
            bound = m.batch;
        }
        vkCmdPushConstants(cmd, pipelineLayout, both, 0, sizeof(DrawData), &m.draw);
        for (auto &part : m.parts) {
            if (last != part.texture) {
                last = part.texture;
                vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout, 1, 1,
                                        &last->set, 0, nullptr);
            }
            vkCmdDrawIndexed(cmd, part.count, 1, m.first + part.first, m.base, 0);
        }
    }
    vkCmdEndRendering(cmd);
    if (ui && ImGui::GetDrawData() && ImGui::GetDrawData()->CmdListsCount) {
        transition(cmd, target.image, colorLayout, colorLayout, colorStage, colorWrite, colorStage,
                   colorWrite | VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT);
        color.imageView = target.view;
        color.resolveImageView = {};
        color.resolveMode = VK_RESOLVE_MODE_NONE;
        color.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        render.pDepthAttachment = nullptr;
        vkCmdBeginRendering(cmd, &render);
        ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), cmd);
        vkCmdEndRendering(cmd);
    }
    if (window)
        transition(cmd, target.image, colorLayout, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, colorStage, colorWrite, 0,
                   0);
    else {
        transition(cmd, target.image, colorLayout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, colorStage,
                   colorWrite, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
        VkBufferImageCopy copy{};
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.imageExtent = {extent.width, extent.height, 1};
        vkCmdCopyImageToBuffer(cmd, target.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback.handle, 1,
                               &copy);
        VkMemoryBarrier2 b{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
        b.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
        b.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        b.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT;
        b.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT;
        VkDependencyInfo d{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        d.memoryBarrierCount = 1;
        d.pMemoryBarriers = &b;
        vkCmdPipelineBarrier2(cmd, &d);
    }
    VK_CHECK(vkEndCommandBuffer(cmd));
}
void Engine::render() {
    if (!vertices.empty() || batches.empty())
        upload();
    if (window && resized) {
        int w = 0, h = 0;
        SDL_GetWindowSizeInPixels(window, &w, &h);
        if (w <= 0 || h <= 0)
            return;
        VK_CHECK(vkDeviceWaitIdle(vk.device));
        releaseTargets();
        createTargets();
        resized = false;
    }
    auto &frame = frames[frameIndex];
    auto wait = [&] { VK_CHECK(vkWaitForFences(vk.device, 1, &frame.fence, VK_TRUE, UINT64_MAX)); };
    wait();
    uint32_t index = 0;
    if (window) {
        auto r =
            vkAcquireNextImageKHR(vk.device, swapchain, UINT64_MAX, frame.acquired, VK_NULL_HANDLE, &index);
        if (r == VK_ERROR_OUT_OF_DATE_KHR) {
            resized = true;
            return;
        }
        if (r == VK_SUBOPTIMAL_KHR)
            resized = true;
        else
            check(r, "acquire");
    }
    auto &target = targets.at(index);
    record(frame, target);
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &frame.cmd;
    VkPipelineStageFlags stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    if (window) {
        submit.waitSemaphoreCount = submit.signalSemaphoreCount = 1;
        submit.pWaitSemaphores = &frame.acquired;
        submit.pWaitDstStageMask = &stage;
        submit.pSignalSemaphores = &target.ready;
    }
    VK_CHECK(vkResetFences(vk.device, 1, &frame.fence));
    VK_CHECK(vkQueueSubmit(vk.queue, 1, &submit, frame.fence));
    if (!window) {
        wait();
        return;
    }
    VkPresentInfoKHR p{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    p.swapchainCount = 1;
    p.pSwapchains = &swapchain;
    p.pImageIndices = &index;
    p.waitSemaphoreCount = 1;
    p.pWaitSemaphores = &target.ready;
    auto result = vkQueuePresentKHR(vk.present, &p);
    if (result == VK_SUBOPTIMAL_KHR || result == VK_ERROR_OUT_OF_DATE_KHR)
        resized = true;
    else
        check(result, "present");
    frameIndex = (frameIndex + 1) % frames.size();
}
std::span<const uint8_t> Engine::pixels() const {
    if (!readback.mapped)
        return {};
    return {static_cast<const uint8_t *>(readback.mapped), size_t(extent.width) * extent.height * 4};
}
} // namespace vkeng
