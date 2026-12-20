#include "Engine.h"
#include "ImageLoader.h"
#include <GLFW/glfw3.h>
#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace vkeng {

namespace {

// Vertex layout sanity: packed pos(12)+normal(12)+uv(8)+tint(12) = 44, matching the
// shader's attribute locations 0/1/2/3.
static_assert(sizeof(glm::vec3) == 12, "glm::vec3 must be 12 bytes");
static_assert(sizeof(Vertex) == 44, "Vertex must be 44 bytes (packed)");

// Offscreen target stays UNORM; the shader gamma/sRGB-encodes its linear
// lighting output, so no double conversion happens on readback.
constexpr vk::Format kOffscreenFormat = vk::Format::eB8G8R8A8Unorm;
constexpr std::array<float, 4> kClearColor{{0.13f, 0.16f, 0.22f, 1.0f}}; // sky

vk::ImageAspectFlags depthAspect(vk::Format f) {
    if (f == vk::Format::eD24UnormS8Uint || f == vk::Format::eD32SfloatS8Uint)
        return vk::ImageAspectFlagBits::eDepth | vk::ImageAspectFlagBits::eStencil;
    return vk::ImageAspectFlagBits::eDepth;
}

// Read a SPIR-V file and reinterpret its bytes as little-endian 32-bit words.
// (Never build the word vector from char iterators — that widens each byte.)
std::vector<uint32_t> loadSpirv(const std::string& path) {
    std::ifstream f(path, std::ios::ate | std::ios::binary);
    if (!f) throw std::runtime_error("missing SPIR-V module: " + path);
    const std::streamsize size = f.tellg();
    if (size <= 0 || (size % static_cast<std::streamsize>(sizeof(uint32_t))) != 0)
        throw std::runtime_error("invalid SPIR-V module: " + path);
    f.seekg(0);
    std::vector<char> bytes(static_cast<size_t>(size));
    f.read(bytes.data(), size);
    std::vector<uint32_t> code(static_cast<size_t>(size) / sizeof(uint32_t));
    std::memcpy(code.data(), bytes.data(), code.size() * sizeof(uint32_t));
    return code;
}

} // namespace

Engine::Engine() : shaderDirectory_(VKENGINE_SHADER_DIR) {}

Engine::~Engine() { shutdown(); }

// ---------------------------------------------------------------------------
// Descriptor layouts / pool / scene UBO
// ---------------------------------------------------------------------------

void Engine::createDescriptorLayouts() {
    // Set 0: scene UBO, read by both stages.
    vk::DescriptorSetLayoutBinding sceneBinding{};
    sceneBinding.setBinding(0)
        .setDescriptorType(vk::DescriptorType::eUniformBuffer)
        .setDescriptorCount(1)
        .setStageFlags(vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment);
    vk::DescriptorSetLayoutCreateInfo sceneLci{};
    sceneLci.setBindings(sceneBinding);
    sceneSetLayout_ = ctx_.device.createDescriptorSetLayout(sceneLci);

    // Set 1: object UBO + combined image sampler.
    std::array<vk::DescriptorSetLayoutBinding, 2> objBindings{{
        vk::DescriptorSetLayoutBinding{}
            .setBinding(0)
            .setDescriptorType(vk::DescriptorType::eUniformBuffer)
            .setDescriptorCount(1)
            .setStageFlags(vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment),
        vk::DescriptorSetLayoutBinding{}
            .setBinding(1)
            .setDescriptorType(vk::DescriptorType::eCombinedImageSampler)
            .setDescriptorCount(1)
            .setStageFlags(vk::ShaderStageFlagBits::eFragment),
    }};
    vk::DescriptorSetLayoutCreateInfo objLci{};
    objLci.setBindings(objBindings);
    objectSetLayout_ = ctx_.device.createDescriptorSetLayout(objLci);

    std::array<vk::DescriptorSetLayout, 2> layouts{sceneSetLayout_, objectSetLayout_};
    vk::PipelineLayoutCreateInfo plci{};
    plci.setSetLayouts(layouts);
    pipelineLayout_ = ctx_.device.createPipelineLayout(plci);
}

void Engine::createDescriptorPool() {
    std::array<vk::DescriptorPoolSize, 2> sizes{{
        {vk::DescriptorType::eUniformBuffer, 256},
        {vk::DescriptorType::eCombinedImageSampler, 256},
    }};
    vk::DescriptorPoolCreateInfo pci{};
    pci.setMaxSets(256)
       .setPoolSizes(sizes)
       .setFlags(vk::DescriptorPoolCreateFlagBits::eFreeDescriptorSet);
    descriptorPool_ = ctx_.device.createDescriptorPool(pci);
}

void Engine::createSceneResources() {
    sceneUBO_ = ctx_.createBuffer(
        sizeof(SceneUBO),
        vk::BufferUsageFlagBits::eUniformBuffer,
        vk::MemoryPropertyFlagBits::eHostVisible | vk::MemoryPropertyFlagBits::eHostCoherent);
    vk::DeviceMemory mem = ctx_.getBufferMemory(sceneUBO_);
    sceneUBOMapped_ = ctx_.device.mapMemory(mem, 0, sizeof(SceneUBO));

    vk::DescriptorSetAllocateInfo dai{};
    dai.setDescriptorPool(descriptorPool_).setSetLayouts(sceneSetLayout_);
    sceneSet_ = ctx_.device.allocateDescriptorSets(dai)[0];

    vk::DescriptorBufferInfo dbi{};
    dbi.setBuffer(sceneUBO_).setOffset(0).setRange(sizeof(SceneUBO));
    vk::WriteDescriptorSet w{};
    w.setDstSet(sceneSet_).setDstBinding(0)
     .setDescriptorType(vk::DescriptorType::eUniformBuffer)
     .setDescriptorCount(1).setPBufferInfo(&dbi);
    ctx_.device.updateDescriptorSets(w, {});
}

void Engine::updateSceneUBO() {
    if (!sceneUBOMapped_) return;
    // The projection aspect must match the *actual* render target — the
    // swapchain extent when windowed (it changes on resize), the configured
    // size when headless — otherwise the image is stretched after a resize.
    const uint32_t rw = ctx_.headless ? cfg_.width : swapchainExtent_.width;
    const uint32_t rh = ctx_.headless ? cfg_.height : swapchainExtent_.height;
    const float aspect = (rw > 0 && rh > 0) ? static_cast<float>(rw) / static_cast<float>(rh) : 1.0f;
    SceneUBO d{};
    d.view = camera_.viewMatrix();
    d.proj = camera_.projectionMatrix(aspect);
    d.lightDir = glm::vec4(lightDir_, 0.0f);
    d.lightColor = glm::vec4(lightColor_, 0.0f);
    d.viewPos = glm::vec4(camera_.eyePosition(), 0.0f);
    d.ambient = glm::vec4(ambient_, 0.0f);
    std::memcpy(sceneUBOMapped_, &d, sizeof(d));
}

// ---------------------------------------------------------------------------
// Textures (all owned by the Engine; see Texture for the RAII resource)
// ---------------------------------------------------------------------------

Texture* Engine::createTexture(uint32_t width, uint32_t height, const void* rgba,
                               const TextureParams& params) {
    auto tex = std::make_unique<Texture>();
    if (!tex->createFromRGBA8(ctx_, width, height, rgba, params)) {
        std::cerr << "[engine] texture creation failed (" << width << "x" << height << ")\n";
        return nullptr;
    }
    textures_.push_back(std::move(tex));
    return textures_.back().get();
}

Texture* Engine::loadTextureFile(const std::string& path, const TextureParams& params) {
    ImageData img;
    if (!loadImageFile(path, img)) return nullptr;
    return createTexture(img.width, img.height, img.rgba.data(), params);
}

Texture* Engine::makeCheckerTexture(uint32_t cells, glm::vec3 a, glm::vec3 b) {
    const uint32_t res = cells * 8; // 8 px per cell
    std::vector<uint8_t> px(static_cast<size_t>(res) * res * 4);
    auto toByte = [](float c) {
        return static_cast<uint8_t>(std::clamp(c, 0.0f, 1.0f) * 255.0f);
    };
    for (uint32_t y = 0; y < res; y++) {
        for (uint32_t x = 0; x < res; x++) {
            const bool on = ((x / 8) + (y / 8)) % 2 == 0;
            const glm::vec3 c = on ? a : b;
            uint8_t* p = &px[(static_cast<size_t>(y) * res + x) * 4];
            p[0] = toByte(c.r); p[1] = toByte(c.g); p[2] = toByte(c.b); p[3] = 255;
        }
    }
    TextureParams params;
    params.format = vk::Format::eR8G8B8A8Srgb;
    params.mipmaps = true;
    params.addressMode = vk::SamplerAddressMode::eRepeat;
    return createTexture(res, res, px.data(), params);
}

void Engine::createDefaultTexture() {
    const uint8_t white[4] = {255, 255, 255, 255};
    TextureParams params;
    params.format = vk::Format::eR8G8B8A8Srgb;
    params.mipmaps = false; // 1x1
    params.addressMode = vk::SamplerAddressMode::eRepeat;
    defaultTex_ = createTexture(1, 1, white, params);
}

// ---------------------------------------------------------------------------
// Depth
// ---------------------------------------------------------------------------

vk::Format Engine::findSupportedFormat(vk::PhysicalDevice physical,
                                       const std::vector<vk::Format>& candidates,
                                       vk::FormatFeatureFlags feats) {
    for (auto f : candidates) {
        auto fp = physical.getFormatProperties(f);
        if ((fp.optimalTilingFeatures & feats) == feats) return f;
    }
    return candidates[0];
}

void Engine::createRenderTargets(uint32_t w, uint32_t h) {
    depthFormat_ = findSupportedFormat(
        ctx_.physical,
        {vk::Format::eD32Sfloat, vk::Format::eD24UnormS8Uint, vk::Format::eD32SfloatS8Uint},
        vk::FormatFeatureFlagBits::eDepthStencilAttachment);
    const auto colorFormat = ctx_.headless ? kOffscreenFormat : swapchainFormat_;
    const auto supported = [&](vk::Format format, vk::ImageUsageFlags use) {
        return ctx_.physical.getImageFormatProperties(format, vk::ImageType::e2D,
            vk::ImageTiling::eOptimal, use, {}).sampleCounts;
    };
    const auto& limits = ctx_.props.limits;
    const auto common = limits.framebufferColorSampleCounts & limits.framebufferDepthSampleCounts
        & supported(colorFormat, vk::ImageUsageFlagBits::eColorAttachment)
        & supported(depthFormat_, vk::ImageUsageFlagBits::eDepthStencilAttachment);
    using Samples = vk::SampleCountFlagBits;
    samples_ = (common & Samples::e4) ? Samples::e4 :
               (common & Samples::e2) ? Samples::e2 : Samples::e1;
    std::cout << "[engine] target " << w << "x" << h << ", samples "
              << static_cast<unsigned>(samples_) << "\n";

    vk::ImageCreateInfo ici{};
    ici.setImageType(vk::ImageType::e2D)
       .setFormat(depthFormat_)
       .setExtent({w, h, 1})
       .setMipLevels(1).setArrayLayers(1)
       .setSamples(samples_)
       .setTiling(vk::ImageTiling::eOptimal)
       .setUsage(vk::ImageUsageFlagBits::eDepthStencilAttachment)
       .setSharingMode(vk::SharingMode::eExclusive);
    depthImage_ = ctx_.device.createImage(ici);

    vk::MemoryRequirements req = ctx_.device.getImageMemoryRequirements(depthImage_);
    vk::MemoryAllocateInfo ai{};
    ai.setAllocationSize(req.size)
     .setMemoryTypeIndex(ctx_.findMemoryType(req.memoryTypeBits, vk::MemoryPropertyFlagBits::eDeviceLocal));
    depthMemory_ = ctx_.device.allocateMemory(ai);
    ctx_.device.bindImageMemory(depthImage_, depthMemory_, 0);

    vk::ImageViewCreateInfo vi{};
    vi.setImage(depthImage_).setViewType(vk::ImageViewType::e2D).setFormat(depthFormat_)
      .setSubresourceRange({depthAspect(depthFormat_), 0, 1, 0, 1});
    depthView_ = ctx_.device.createImageView(vi);
    if (samples_ == Samples::e1) return;

    ici.setFormat(colorFormat).setUsage(vk::ImageUsageFlagBits::eColorAttachment);
    msColor_ = ctx_.device.createImage(ici);
    req = ctx_.device.getImageMemoryRequirements(msColor_);
    ai.setAllocationSize(req.size)
      .setMemoryTypeIndex(ctx_.findMemoryType(req.memoryTypeBits, vk::MemoryPropertyFlagBits::eDeviceLocal));
    msMemory_ = ctx_.device.allocateMemory(ai);
    ctx_.device.bindImageMemory(msColor_, msMemory_, 0);
    vi.setImage(msColor_).setFormat(colorFormat)
      .setSubresourceRange({vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1});
    msView_ = ctx_.device.createImageView(vi);
}

void Engine::destroyRenderTargets() {
    if (depthView_) { ctx_.device.destroyImageView(depthView_); depthView_ = VK_NULL_HANDLE; }
    if (depthImage_) { ctx_.device.destroyImage(depthImage_); depthImage_ = VK_NULL_HANDLE; }
    if (depthMemory_) { ctx_.device.freeMemory(depthMemory_); depthMemory_ = VK_NULL_HANDLE; }
    if (msView_) { ctx_.device.destroyImageView(msView_); msView_ = nullptr; }
    if (msColor_) { ctx_.device.destroyImage(msColor_); msColor_ = nullptr; }
    if (msMemory_) { ctx_.device.freeMemory(msMemory_); msMemory_ = nullptr; }
}

// ---------------------------------------------------------------------------
// Render pass
// ---------------------------------------------------------------------------

void Engine::createRenderPass(vk::Format colorFormat) {
    // A single-sample swapchain/readback target receives the resolved color.
    const auto outputLayout = ctx_.headless ? vk::ImageLayout::eTransferSrcOptimal
                                            : vk::ImageLayout::ePresentSrcKHR;
    std::array<vk::AttachmentDescription, 3> attachments{};
    attachments[0].setFormat(colorFormat).setSamples(samples_)
        .setLoadOp(vk::AttachmentLoadOp::eClear)
        .setStoreOp(msView_ ? vk::AttachmentStoreOp::eDontCare : vk::AttachmentStoreOp::eStore)
        .setFinalLayout(msView_ ? vk::ImageLayout::eColorAttachmentOptimal : outputLayout);
    attachments[1].setFormat(depthFormat_).setSamples(samples_)
        .setLoadOp(vk::AttachmentLoadOp::eClear).setStoreOp(vk::AttachmentStoreOp::eDontCare)
        .setFinalLayout(vk::ImageLayout::eDepthStencilAttachmentOptimal);
    attachments[2].setFormat(colorFormat).setSamples(vk::SampleCountFlagBits::e1)
        .setLoadOp(vk::AttachmentLoadOp::eDontCare).setStoreOp(vk::AttachmentStoreOp::eStore)
        .setFinalLayout(outputLayout);
    vk::AttachmentReference resolve{2, vk::ImageLayout::eColorAttachmentOptimal};
    std::array<vk::AttachmentReference, 2> refs{{
        {0, vk::ImageLayout::eColorAttachmentOptimal},
        {1, vk::ImageLayout::eDepthStencilAttachmentOptimal},
    }};

    vk::SubpassDescription subpass{};
    subpass.setPipelineBindPoint(vk::PipelineBindPoint::eGraphics)
           .setColorAttachments(refs[0])
           .setPDepthStencilAttachment(&refs[1]);

    vk::RenderPassCreateInfo rci{};
    if (msView_) subpass.setPResolveAttachments(&resolve);
    rci.setAttachmentCount(msView_ ? 3u : 2u).setPAttachments(attachments.data()).setSubpasses(subpass);
    renderPass_ = ctx_.device.createRenderPass(rci);
}

// ---------------------------------------------------------------------------
// Graphics pipeline
// ---------------------------------------------------------------------------

void Engine::createGraphicsPipeline() {
    // loadSpirv throws on a missing/invalid module, so we can never end up
    // binding a null pipeline later (the old code silently returned instead).
    std::vector<uint32_t> vertCode = loadSpirv(shaderDirectory_ + "/mesh.vert.spv");
    std::vector<uint32_t> fragCode = loadSpirv(shaderDirectory_ + "/mesh.frag.spv");

    vk::ShaderModuleCreateInfo smci{};
    smci.setCode(vertCode);
    vk::ShaderModule vertMod = ctx_.device.createShaderModule(smci);
    smci.setCode(fragCode);
    vk::ShaderModule fragMod = ctx_.device.createShaderModule(smci);

    std::array<vk::PipelineShaderStageCreateInfo, 2> stages{{
        vk::PipelineShaderStageCreateInfo{}.setStage(vk::ShaderStageFlagBits::eVertex).setModule(vertMod).setPName("main"),
        vk::PipelineShaderStageCreateInfo{}.setStage(vk::ShaderStageFlagBits::eFragment).setModule(fragMod).setPName("main"),
    }};

    vk::VertexInputBindingDescription binding{};
    binding.setBinding(0).setStride(sizeof(Vertex)).setInputRate(vk::VertexInputRate::eVertex);
    std::array<vk::VertexInputAttributeDescription, 4> attrs{{
        vk::VertexInputAttributeDescription{}.setLocation(0).setBinding(0)
            .setFormat(vk::Format::eR32G32B32Sfloat).setOffset(offsetof(Vertex, pos)),
        vk::VertexInputAttributeDescription{}.setLocation(1).setBinding(0)
            .setFormat(vk::Format::eR32G32B32Sfloat).setOffset(offsetof(Vertex, normal)),
        vk::VertexInputAttributeDescription{}.setLocation(2).setBinding(0)
            .setFormat(vk::Format::eR32G32Sfloat).setOffset(offsetof(Vertex, uv)),
        vk::VertexInputAttributeDescription{}.setLocation(3).setBinding(0)
            .setFormat(vk::Format::eR32G32B32Sfloat).setOffset(offsetof(Vertex, tint)),
    }};
    vk::PipelineVertexInputStateCreateInfo vi{};
    vi.setVertexBindingDescriptions(binding).setVertexAttributeDescriptions(attrs);

    vk::PipelineInputAssemblyStateCreateInfo ia{};
    ia.setTopology(vk::PrimitiveTopology::eTriangleList);

    std::array<vk::DynamicState, 2> dynStates{vk::DynamicState::eViewport, vk::DynamicState::eScissor};
    vk::PipelineDynamicStateCreateInfo dyn{};
    dyn.setDynamicStates(dynStates);

    vk::PipelineViewportStateCreateInfo vp{};
    vp.setViewportCount(1).setScissorCount(1);

    vk::PipelineRasterizationStateCreateInfo rs{};
    rs.setPolygonMode(vk::PolygonMode::eFill)
      .setCullMode(vk::CullModeFlagBits::eNone) // winding-agnostic for the demo
      .setFrontFace(vk::FrontFace::eCounterClockwise)
      .setLineWidth(1.0f);

    vk::PipelineMultisampleStateCreateInfo ms{};
    ms.setRasterizationSamples(samples_);

    std::array<vk::PipelineColorBlendAttachmentState, 1> blend{{
        vk::PipelineColorBlendAttachmentState{}
            .setColorWriteMask(vk::ColorComponentFlagBits::eR | vk::ColorComponentFlagBits::eG |
                               vk::ColorComponentFlagBits::eB | vk::ColorComponentFlagBits::eA)
            .setBlendEnable(VK_FALSE),
    }};
    vk::PipelineColorBlendStateCreateInfo cb{};
    cb.setLogicOp(vk::LogicOp::eCopy).setAttachments(blend);

    vk::PipelineDepthStencilStateCreateInfo ds{};
    ds.setDepthTestEnable(VK_TRUE).setDepthWriteEnable(VK_TRUE)
      .setDepthCompareOp(vk::CompareOp::eLess).setStencilTestEnable(VK_FALSE);

    if (!pipelineCache_)
        pipelineCache_ = ctx_.device.createPipelineCache(vk::PipelineCacheCreateInfo{});

    vk::GraphicsPipelineCreateInfo gpci{};
    gpci.setStages(stages)
        .setPVertexInputState(&vi)
        .setPInputAssemblyState(&ia)
        .setPViewportState(&vp)
        .setPRasterizationState(&rs)
        .setPMultisampleState(&ms)
        .setPDepthStencilState(&ds)
        .setPColorBlendState(&cb)
        .setPDynamicState(&dyn)
        .setLayout(pipelineLayout_)
        .setRenderPass(renderPass_)
        .setSubpass(0);

    pipeline_ = ctx_.device.createGraphicsPipeline(pipelineCache_, gpci).value;

    ctx_.device.destroyShaderModule(vertMod);
    ctx_.device.destroyShaderModule(fragMod);
}

// ---------------------------------------------------------------------------
// Swapchain (windowed)
// ---------------------------------------------------------------------------

void Engine::createSwapchain() {
    auto caps = ctx_.physical.getSurfaceCapabilitiesKHR(surface_, dispatch_);
    auto formats = ctx_.physical.getSurfaceFormatsKHR(surface_, dispatch_);
    auto modes = ctx_.physical.getSurfacePresentModesKHR(surface_, dispatch_);
    if (formats.empty() || modes.empty())
        throw std::runtime_error("surface has no formats or present modes");

    // Prefer a non-sRGB target: the shader already sRGB-encodes its linear
    // output, so an sRGB target would double-convert. Fall back to the first
    // concrete format the surface offers.
    swapchainFormat_ = vk::Format::eB8G8R8A8Unorm;
    bool offered = false;
    for (auto& f : formats)
        if (f.format == swapchainFormat_) { offered = true; break; }
    if (!offered) {
        for (auto& f : formats)
            if (f.format != vk::Format::eUndefined) { swapchainFormat_ = f.format; break; }
    }

    vk::PresentModeKHR presentMode = vk::PresentModeKHR::eFifo;
    for (auto m : modes)
        if (m == vk::PresentModeKHR::eMailbox) { presentMode = m; break; }

    swapchainExtent_.width = caps.currentExtent.width;
    swapchainExtent_.height = caps.currentExtent.height;
    if (caps.currentExtent.width == UINT32_MAX) {
        // Wayland reports a variable extent. Use actual pixels, including HiDPI scaling.
        int width, height;
        glfwGetFramebufferSize(window_, &width, &height);
        swapchainExtent_ = vk::Extent2D{uint32_t(std::max(width,1)), uint32_t(std::max(height,1))};
    }
    swapchainExtent_.width = std::clamp(swapchainExtent_.width, caps.minImageExtent.width, caps.maxImageExtent.width);
    swapchainExtent_.height = std::clamp(swapchainExtent_.height, caps.minImageExtent.height, caps.maxImageExtent.height);

    uint32_t minCount = std::max(2u, caps.minImageCount);
    uint32_t imgCount = caps.maxImageCount > 0 ? std::min(minCount, caps.maxImageCount) : minCount;

    // We write sRGB-encoded values into a UNORM target, so describe the surface
    // as sRGB-nonlinear (the previous identity/else ternary had two identical
    // branches and was dead code).
    swapchainColorSpace_ = vk::ColorSpaceKHR::eSrgbNonlinear;

    vk::SwapchainCreateInfoKHR sci{};
    sci.setSurface(surface_)
       .setMinImageCount(imgCount)
       .setImageFormat(swapchainFormat_)
       .setImageColorSpace(swapchainColorSpace_)
       .setImageExtent(swapchainExtent_)
       .setImageArrayLayers(1)
       .setImageUsage(vk::ImageUsageFlagBits::eColorAttachment | vk::ImageUsageFlagBits::eTransferSrc)
       .setPreTransform(caps.currentTransform)
       .setCompositeAlpha(vk::CompositeAlphaFlagBitsKHR::eOpaque)
       .setPresentMode(presentMode)
       .setClipped(VK_TRUE);

    std::array<uint32_t, 2> fams{ctx_.graphicsFamily, ctx_.presentFamily};
    if (ctx_.graphicsFamily != ctx_.presentFamily) {
        sci.setImageSharingMode(vk::SharingMode::eConcurrent).setQueueFamilyIndices(fams);
    } else {
        sci.setImageSharingMode(vk::SharingMode::eExclusive);
    }

    swapchain_ = ctx_.device.createSwapchainKHR(sci, nullptr, dispatch_);
    swapchainImages_ = ctx_.device.getSwapchainImagesKHR(swapchain_, dispatch_);

    for (auto img : swapchainImages_) {
        vk::ImageViewCreateInfo vi{};
        vi.setImage(img).setViewType(vk::ImageViewType::e2D).setFormat(swapchainFormat_)
          .setSubresourceRange({vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1});
        swapchainViews_.push_back(ctx_.device.createImageView(vi));
    }
}

void Engine::cleanupSwapchain() {
    for (auto sem : presentSemaphores_) ctx_.device.destroySemaphore(sem);
    presentSemaphores_.clear();
    for (auto fb : swapchainFbs_) ctx_.device.destroyFramebuffer(fb);
    swapchainFbs_.clear();
    for (auto v : swapchainViews_) ctx_.device.destroyImageView(v);
    swapchainViews_.clear();
    swapchainImages_.clear();
    if (swapchain_) {
        ctx_.device.destroySwapchainKHR(swapchain_, nullptr, dispatch_);
        swapchain_ = VK_NULL_HANDLE;
    }
}

// Recreate the swapchain after a window resize (or an out-of-date acquire).
// Blocks until the window has a non-zero size, then rebuilds swapchain + depth
// + framebuffers. The render pass and pipeline are format-stable and reused.
void Engine::recreateSwapchain() {
    int w = 0, h = 0;
    while ((w == 0 || h == 0) && !glfwWindowShouldClose(window_)) {
        glfwGetFramebufferSize(window_, &w, &h);
        if (w == 0 || h == 0) glfwWaitEvents();
    }
    if (w == 0 || h == 0) return; // window closed while minimized

    ctx_.device.waitIdle();
    cleanupSwapchain();
    destroyRenderTargets();
    createSwapchain();
    createRenderTargets(swapchainExtent_.width, swapchainExtent_.height);
    createFramebuffers();
}

// ---------------------------------------------------------------------------
// Offscreen target (headless)
// ---------------------------------------------------------------------------

void Engine::createOffscreen() {
    vk::ImageCreateInfo ici{};
    ici.setImageType(vk::ImageType::e2D)
       .setFormat(kOffscreenFormat)
       .setExtent({cfg_.width, cfg_.height, 1})
       .setMipLevels(1).setArrayLayers(1)
       .setSamples(vk::SampleCountFlagBits::e1)
       .setTiling(vk::ImageTiling::eOptimal)
       .setUsage(vk::ImageUsageFlagBits::eColorAttachment | vk::ImageUsageFlagBits::eTransferSrc)
       .setSharingMode(vk::SharingMode::eExclusive);
    offscreenColor_ = ctx_.device.createImage(ici);
    vk::MemoryRequirements req = ctx_.device.getImageMemoryRequirements(offscreenColor_);
    vk::MemoryAllocateInfo ai{};
    ai.setAllocationSize(req.size)
     .setMemoryTypeIndex(ctx_.findMemoryType(req.memoryTypeBits, vk::MemoryPropertyFlagBits::eDeviceLocal));
    offscreenColorMem_ = ctx_.device.allocateMemory(ai);
    ctx_.device.bindImageMemory(offscreenColor_, offscreenColorMem_, 0);

    vk::ImageViewCreateInfo vi{};
    vi.setImage(offscreenColor_).setViewType(vk::ImageViewType::e2D).setFormat(kOffscreenFormat)
      .setSubresourceRange({vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1});
    offscreenColorView_ = ctx_.device.createImageView(vi);

    size_t pixels = static_cast<size_t>(cfg_.width) * cfg_.height * 4;
    readbackBuffer_ = ctx_.createBuffer(
        pixels, vk::BufferUsageFlagBits::eTransferDst,
        vk::MemoryPropertyFlagBits::eHostVisible | vk::MemoryPropertyFlagBits::eHostCoherent);
    headlessPixels_.resize(pixels);
}

vk::Framebuffer Engine::makeFramebuffer(vk::ImageView target, vk::Extent2D extent) {
    std::array<vk::ImageView, 3> views{msView_ ? msView_ : target, depthView_, target};
    vk::FramebufferCreateInfo fi{};
    fi.setRenderPass(renderPass_).setPAttachments(views.data()).setAttachmentCount(msView_ ? 3u : 2u)
      .setWidth(extent.width).setHeight(extent.height).setLayers(1);
    return ctx_.device.createFramebuffer(fi);
}

void Engine::createFramebuffers() {
    for (auto view : swapchainViews_) {
        swapchainFbs_.push_back(makeFramebuffer(view, swapchainExtent_));
        presentSemaphores_.push_back(ctx_.device.createSemaphore(vk::SemaphoreCreateInfo{}));
    }
}

// ---------------------------------------------------------------------------
// Recording
// ---------------------------------------------------------------------------

void Engine::recordSceneDraws(vk::CommandBuffer cmd, vk::Extent2D extent) {
    cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, pipeline_);
    cmd.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, pipelineLayout_, 0,
                           std::array<vk::DescriptorSet, 1>{sceneSet_}, {});
    vk::Viewport vp{0.0f, 0.0f, static_cast<float>(extent.width), static_cast<float>(extent.height), 0.0f, 1.0f};
    vk::Rect2D sc{{0, 0}, extent};
    cmd.setViewport(0, vp);
    cmd.setScissor(0, sc);

    // Single frame in flight. Only touch mapped buffers after waiting for its fence.
    auto draw = [&](Mesh* m) {
        if (!m->visible()) return;
        m->uploadUniforms();
        cmd.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, pipelineLayout_, 1,
                               std::array<vk::DescriptorSet, 1>{m->descriptorSet()}, {});
        cmd.bindVertexBuffers(0, std::array<vk::Buffer, 1>{m->vertexBuffer()}, {0});
        cmd.bindIndexBuffer(m->indexBuffer(), 0, vk::IndexType::eUint32);
        cmd.drawIndexed(m->indexCount(), 1, 0, 0, 0);
    };
    for (auto& m : meshes_) if (m.get() != overlay_) draw(m.get());
    if (overlay_) draw(overlay_);
}

void Engine::recordCommandBuffer(vk::CommandBuffer cmd, vk::Framebuffer fb, vk::Extent2D extent) {
    cmd.begin(vk::CommandBufferBeginInfo{vk::CommandBufferUsageFlagBits::eOneTimeSubmit});

    std::array<vk::ClearValue, 2> clears{{
        vk::ClearValue{vk::ClearColorValue(kClearColor)},
        vk::ClearValue{vk::ClearDepthStencilValue(1.0f, 0)},
    }};
    vk::RenderPassBeginInfo rpi{};
    rpi.setRenderPass(renderPass_).setFramebuffer(fb).setRenderArea(vk::Rect2D{{0, 0}, extent})
       .setClearValues(clears);
    cmd.beginRenderPass(rpi, vk::SubpassContents::eInline);

    recordSceneDraws(cmd, extent);

    cmd.endRenderPass();
    cmd.end();
}

// ---------------------------------------------------------------------------
// Init / shutdown
// ---------------------------------------------------------------------------

bool Engine::initHeadless(const EngineConfig& cfg) {
    cfg_ = cfg;
    cfg_.headless = true;
    camera_.setPosition(35.0f, 28.0f, 7.5f);

    ContextInit ci;
    ci.appName = "vkengine-headless";
    if (!ctx_.createInstance(ci)) return false;
    if (!ctx_.createDevice(ci)) return false;
    ctx_.headless = true;

    dispatch_ = vk::detail::DispatchLoaderDynamic(ctx_.instance, vkGetInstanceProcAddr,
                                                  ctx_.device, vkGetDeviceProcAddr);

    createDescriptorLayouts();
    createDescriptorPool();
    createSceneResources();
    createDefaultTexture();
    createOffscreen();
    createRenderTargets(cfg_.width, cfg_.height);
    createRenderPass(kOffscreenFormat);
    createGraphicsPipeline();

    offscreenFb_ = makeFramebuffer(offscreenColorView_, {cfg_.width, cfg_.height});

    std::cout << "[engine] headless init ok (" << cfg_.width << "x" << cfg_.height << ")\n";
    return true;
}

bool Engine::initWindowed(GLFWwindow* window, const EngineConfig& cfg) {
    cfg_ = cfg;
    cfg_.headless = false;
    window_ = window;
    camera_.setPosition(35.0f, 28.0f, 7.5f);

    uint32_t glfwExtCount = 0;
    const char** glfwExts = glfwGetRequiredInstanceExtensions(&glfwExtCount);
    std::vector<const char*> exts(glfwExts, glfwExts + glfwExtCount);

    ContextInit ci;
    ci.appName = "vkengine";
    ci.extraInstanceExts = exts;
    if (!ctx_.createInstance(ci)) return false;

    // glfwCreateWindowSurface fills a raw VkSurfaceKHR; vk::SurfaceKHR's native
    // interop is explicit, so wrap the result.
    VkSurfaceKHR rawSurface = VK_NULL_HANDLE;
    if (glfwCreateWindowSurface(ctx_.instance, window, nullptr, &rawSurface) != VK_SUCCESS) {
        std::cerr << "[engine] failed to create window surface\n";
        return false;
    }
    surface_ = vk::SurfaceKHR(rawSurface);
    ci.surface = surface_;
    if (!ctx_.createDevice(ci)) return false;

    dispatch_ = vk::detail::DispatchLoaderDynamic(ctx_.instance, vkGetInstanceProcAddr,
                                                  ctx_.device, vkGetDeviceProcAddr);

    createDescriptorLayouts();
    createDescriptorPool();
    createSceneResources();
    createDefaultTexture();
    createSwapchain();
    createRenderTargets(swapchainExtent_.width, swapchainExtent_.height);
    createRenderPass(swapchainFormat_);
    createGraphicsPipeline();
    createFramebuffers();


    // The scene UBO, depth and MSAA images are shared. Finish their previous use before reuse.

    frameCommandPools_.resize(maxFramesInFlight_);
    frameCommandBuffers_.resize(maxFramesInFlight_);
    for (uint32_t i = 0; i < maxFramesInFlight_; ++i) {
        vk::CommandPoolCreateInfo pci{};
        pci.setQueueFamilyIndex(ctx_.graphicsFamily)
           .setFlags(vk::CommandPoolCreateFlagBits::eResetCommandBuffer);
        frameCommandPools_[i] = ctx_.device.createCommandPool(pci);
        vk::CommandBufferAllocateInfo cai{};
        cai.setCommandPool(frameCommandPools_[i])
           .setLevel(vk::CommandBufferLevel::ePrimary)
           .setCommandBufferCount(1);
        frameCommandBuffers_[i] = ctx_.device.allocateCommandBuffers(cai)[0];
    }

    inFlightFences_.resize(maxFramesInFlight_);
    for (auto& f : inFlightFences_)
        f = ctx_.device.createFence(vk::FenceCreateInfo{vk::FenceCreateFlagBits::eSignaled});
    imageAvailableSemaphore_ = ctx_.device.createSemaphore(vk::SemaphoreCreateInfo{});


    std::cout << "[engine] windowed init ok (" << swapchainExtent_.width << "x" << swapchainExtent_.height
              << ", " << swapchainImages_.size() << " images)\n";
    return true;
}

void Engine::shutdown() {
    if (shutdownDone_) return;
    shutdownDone_ = true;
    if (!ctx_.device) return;
    ctx_.device.waitIdle();

    // Meshes first (they own buffers and reference descriptor sets).
    for (auto& m : meshes_) m->destroy();
    meshes_.clear();
    overlay_ = nullptr;

    // Free every descriptor set (scene + per-mesh) via the pool.
    if (descriptorPool_) { ctx_.device.destroyDescriptorPool(descriptorPool_); descriptorPool_ = VK_NULL_HANDLE; }

    // Textures (image / view / sampler) — only after descriptor sets are gone.
    textures_.clear();
    defaultTex_ = nullptr; // was owned by textures_

    if (sceneUBO_) {
        vk::DeviceMemory m = ctx_.getBufferMemory(sceneUBO_);
        if (sceneUBOMapped_) { ctx_.device.unmapMemory(m); sceneUBOMapped_ = nullptr; }
        ctx_.destroyBuffer(sceneUBO_);
        ctx_.device.freeMemory(m);
    }

    if (pipeline_) { ctx_.device.destroyPipeline(pipeline_); pipeline_ = VK_NULL_HANDLE; }
    if (pipelineCache_) { ctx_.device.destroyPipelineCache(pipelineCache_); pipelineCache_ = VK_NULL_HANDLE; }
    if (renderPass_) { ctx_.device.destroyRenderPass(renderPass_); renderPass_ = VK_NULL_HANDLE; }
    if (pipelineLayout_) { ctx_.device.destroyPipelineLayout(pipelineLayout_); pipelineLayout_ = VK_NULL_HANDLE; }
    if (sceneSetLayout_) { ctx_.device.destroyDescriptorSetLayout(sceneSetLayout_); sceneSetLayout_ = VK_NULL_HANDLE; }
    if (objectSetLayout_) { ctx_.device.destroyDescriptorSetLayout(objectSetLayout_); objectSetLayout_ = VK_NULL_HANDLE; }

    cleanupSwapchain();
    if (offscreenFb_) { ctx_.device.destroyFramebuffer(offscreenFb_); offscreenFb_ = VK_NULL_HANDLE; }
    destroyRenderTargets();
    if (offscreenColorView_) { ctx_.device.destroyImageView(offscreenColorView_); offscreenColorView_ = VK_NULL_HANDLE; }
    if (offscreenColor_) { ctx_.device.destroyImage(offscreenColor_); offscreenColor_ = VK_NULL_HANDLE; }
    if (offscreenColorMem_) { ctx_.device.freeMemory(offscreenColorMem_); offscreenColorMem_ = VK_NULL_HANDLE; }
    if (readbackBuffer_) {
        vk::DeviceMemory m = ctx_.getBufferMemory(readbackBuffer_);
        ctx_.destroyBuffer(readbackBuffer_);
        if (m) ctx_.device.freeMemory(m);
    }

    for (auto p : frameCommandPools_) ctx_.device.destroyCommandPool(p);
    frameCommandPools_.clear();
    frameCommandBuffers_.clear();

    for (auto& f : inFlightFences_) ctx_.device.destroyFence(f);
    inFlightFences_.clear();
    if (imageAvailableSemaphore_) { ctx_.device.destroySemaphore(imageAvailableSemaphore_); imageAvailableSemaphore_ = VK_NULL_HANDLE; }


    if (surface_) { ctx_.instance.destroySurfaceKHR(surface_, nullptr, dispatch_); surface_ = VK_NULL_HANDLE; }
}

// ---------------------------------------------------------------------------
// Scene
// ---------------------------------------------------------------------------

void Engine::setOverlay(const std::vector<Vertex>& vertices) {
    constexpr uint32_t capacity = 32768;
    if (vertices.size() > capacity || vertices.size() % 4)
        throw std::invalid_argument("Invalid overlay size");
    if (!overlay_ && !vertices.empty()) {
        std::vector<uint32_t> indices;
        for (uint32_t i = 0; i < capacity; i += 4)
            indices.insert(indices.end(), {i,i+1,i+2,i,i+2,i+3});
        auto mesh = std::make_unique<Mesh>();
        MeshInitInfo info{};
        info.overlay = true;
        info.ctx = &ctx_;
        info.descriptorPool = descriptorPool_;
        info.objectSetLayout = objectSetLayout_;
        info.textureView = defaultTex_->view();
        info.sampler = defaultTex_->sampler();
        if (!mesh->init(info, std::vector<Vertex>(capacity), indices))
            throw std::runtime_error("Overlay creation failed");
        overlay_ = mesh.get();
        meshes_.push_back(std::move(mesh));
    }
    if (overlay_) {
        overlay_->setVisible(!vertices.empty());
        overlay_->pendingVertices_ = vertices;
        overlay_->indexCount_ = uint32_t(vertices.size()/4)*6;
    }
}

Mesh* Engine::addMesh(const std::vector<Vertex>& verts, const std::vector<uint32_t>& indices,
                      Texture* texture) {
    Texture* tex = texture ? texture : defaultTex_;
    auto mesh = std::make_unique<Mesh>();
    MeshInitInfo mi{};
    mi.ctx = &ctx_;
    mi.descriptorPool = descriptorPool_;
    mi.objectSetLayout = objectSetLayout_;
    mi.textureView = tex ? tex->view() : vk::ImageView{};
    mi.sampler = tex ? tex->sampler() : vk::Sampler{};
    if (!mesh->init(mi, verts, indices)) {
        std::cerr << "[engine] mesh init failed\n";
        return nullptr;
    }
    meshes_.push_back(std::move(mesh));
    return meshes_.back().get();
}

void Engine::setLight(glm::vec3 dirTowardLight, glm::vec3 color, glm::vec3 ambient) {
    lightDir_ = glm::normalize(dirTowardLight);
    lightColor_ = color;
    ambient_ = ambient;
}

// ---------------------------------------------------------------------------
// Render
// ---------------------------------------------------------------------------

void Engine::renderHeadlessFrame() {
    updateSceneUBO();

    vk::CommandBuffer cmd = ctx_.device.allocateCommandBuffers(
        vk::CommandBufferAllocateInfo{ctx_.commandPool, vk::CommandBufferLevel::ePrimary, 1})[0];
    cmd.begin(vk::CommandBufferBeginInfo{vk::CommandBufferUsageFlagBits::eOneTimeSubmit});

    std::array<vk::ClearValue, 2> clears{{
        vk::ClearValue{vk::ClearColorValue(kClearColor)},
        vk::ClearValue{vk::ClearDepthStencilValue(1.0f, 0)},
    }};
    vk::Extent2D extent{cfg_.width, cfg_.height};
    vk::RenderPassBeginInfo rpi{};
    rpi.setRenderPass(renderPass_).setFramebuffer(offscreenFb_).setRenderArea(vk::Rect2D{{0, 0}, extent})
       .setClearValues(clears);
    cmd.beginRenderPass(rpi, vk::SubpassContents::eInline);

    recordSceneDraws(cmd, extent);

    cmd.endRenderPass();

    // The color target's final layout is already TransferSrcOptimal; this
    // access barrier makes its contents readable by the transfer below.
    vk::ImageMemoryBarrier barrier{};
    barrier.setOldLayout(vk::ImageLayout::eTransferSrcOptimal)
           .setNewLayout(vk::ImageLayout::eTransferSrcOptimal)
           .setSrcAccessMask(vk::AccessFlagBits::eColorAttachmentWrite)
           .setDstAccessMask(vk::AccessFlagBits::eTransferRead)
           .setSrcQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
           .setDstQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
           .setImage(offscreenColor_)
           .setSubresourceRange({vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1});
    cmd.pipelineBarrier(vk::PipelineStageFlagBits::eColorAttachmentOutput, vk::PipelineStageFlagBits::eTransfer,
                        {}, {}, {}, barrier);

    vk::BufferImageCopy region{};
    region.setBufferOffset(0)
          .setImageSubresource({vk::ImageAspectFlagBits::eColor, 0, 0, 1})
          .setImageOffset({0, 0, 0})
          .setImageExtent({cfg_.width, cfg_.height, 1});
    cmd.copyImageToBuffer(offscreenColor_, vk::ImageLayout::eTransferSrcOptimal, readbackBuffer_, region);

    cmd.end();
    ctx_.submitAndWait({cmd});
    ctx_.device.freeCommandBuffers(ctx_.commandPool, {cmd});

    readbackOffscreen();
}

void Engine::readbackOffscreen() {
    vk::DeviceMemory mem = ctx_.getBufferMemory(readbackBuffer_);
    size_t bytes = headlessPixels_.size();
    void* mapped = ctx_.device.mapMemory(mem, 0, bytes);
    std::memcpy(headlessPixels_.data(), mapped, bytes);
    ctx_.device.unmapMemory(mem);
}

void Engine::renderWindowedFrame() {
    if (framebufferResized_) {
        recreateSwapchain();
        framebufferResized_ = false;
    }
    if (!swapchain_) return; // window closed during a recreation

    const uint32_t fenceIdx = currentFrame_;
    if (ctx_.device.waitForFences(inFlightFences_[fenceIdx], VK_TRUE, UINT64_MAX) != vk::Result::eSuccess)
        throw std::runtime_error("renderWindowedFrame: fence wait failed");


    uint32_t imageIndex = 0;
    auto acquired = ctx_.device.acquireNextImageKHR(swapchain_, UINT64_MAX, imageAvailableSemaphore_,
                                                    vk::Fence{}, &imageIndex, dispatch_);
    if (acquired == vk::Result::eErrorOutOfDateKHR) {
        framebufferResized_ = true;
        return;
    }
    if (acquired != vk::Result::eSuccess && acquired != vk::Result::eSuboptimalKHR)
        throw std::runtime_error("Vulkan image acquisition failed");
    if (imageIndex >= swapchainFbs_.size())
        throw std::runtime_error("Invalid swapchain image index");

    // Use this frame-in-flight's own pool/buffer; resetting it can only affect
    // this frame's previous command buffer, which the fence wait above proved idle.
    vk::CommandBuffer cmd = frameCommandBuffers_[fenceIdx];
    ctx_.device.resetCommandPool(frameCommandPools_[fenceIdx], vk::CommandPoolResetFlagBits::eReleaseResources);
    recordCommandBuffer(cmd, swapchainFbs_[imageIndex], swapchainExtent_);

    updateSceneUBO();

    std::array<vk::Semaphore, 1> waitSem{imageAvailableSemaphore_};
    std::array<vk::Semaphore, 1> signalSem{presentSemaphores_[imageIndex]};
    std::array<vk::PipelineStageFlags, 1> waitStage{vk::PipelineStageFlagBits::eColorAttachmentOutput};
    std::array<vk::CommandBuffer, 1> cmds{cmd};
    vk::SubmitInfo si{};
    si.setWaitSemaphores(waitSem).setWaitDstStageMask(waitStage)
      .setCommandBuffers(cmds)
      .setSignalSemaphores(signalSem);
    ctx_.device.resetFences(inFlightFences_[fenceIdx]);
    ctx_.graphicsQueue.submit(si, inFlightFences_[fenceIdx]);

    std::array<vk::SwapchainKHR, 1> sw{swapchain_};
    std::array<uint32_t, 1> idx{imageIndex};
    vk::PresentInfoKHR pi{};
    pi.setWaitSemaphores(signalSem)
      .setSwapchainCount(1).setPSwapchains(sw.data()).setPImageIndices(idx.data());
    const auto result = ctx_.presentQueue.presentKHR(&pi, dispatch_);
    if (result == vk::Result::eErrorOutOfDateKHR || result == vk::Result::eSuboptimalKHR)
        framebufferResized_ = true;
    else if (result != vk::Result::eSuccess)
        throw std::runtime_error("Vulkan presentation failed");

    currentFrame_ = (currentFrame_ + 1) % maxFramesInFlight_;
}

} // namespace vkeng