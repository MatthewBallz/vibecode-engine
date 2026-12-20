#include "Engine.h"
#include <GLFW/glfw3.h>
#include <iostream>
#include <fstream>
#include <cstring>
#include <array>
#include <cstddef>
#include <algorithm>

namespace vkeng {

namespace {

// Layout sanity: packed pos(12)+normal(12)+uv(8) = 32, matching the shader's
// natural attribute packing at locations 0/1/2.
static_assert(sizeof(glm::vec3) == 12, "glm::vec3 must be 12 bytes");
static_assert(sizeof(Vertex) == 32, "Vertex must be 32 bytes (packed)");

constexpr vk::Format kOffscreenFormat = vk::Format::eB8G8R8A8Unorm;
constexpr std::array<float, 4> kClearColor{{0.13f, 0.16f, 0.22f, 1.0f}}; // sky (gamma-encoded)

std::vector<char> readFileBytes(const std::string& path) {
    std::ifstream f(path, std::ios::ate | std::ios::binary);
    if (!f) { std::cerr << "[engine] cannot open " << path << "\n"; return {}; }
    std::streamsize size = f.tellg();
    f.seekg(0);
    std::vector<char> buf(size);
    f.read(buf.data(), size);
    return buf;
}

vk::ImageAspectFlags depthAspect(vk::Format f) {
    if (f == vk::Format::eD24UnormS8Uint || f == vk::Format::eD32SfloatS8Uint)
        return vk::ImageAspectFlagBits::eDepth | vk::ImageAspectFlagBits::eStencil;
    return vk::ImageAspectFlagBits::eDepth;
}

} // namespace

Engine::~Engine() { shutdown(); }

// ---------------------------------------------------------------------------
// Descriptor layouts / pool / scene UBO
// ---------------------------------------------------------------------------

void Engine::createDescriptorLayouts() {
    // Set 0: scene UBO (view/proj/light), read by both stages.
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
    float aspect = static_cast<float>(cfg_.width) / static_cast<float>(cfg_.height);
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
// Textures
// ---------------------------------------------------------------------------

bool Engine::createTexture2D(uint32_t w, uint32_t h, vk::Format fmt, const void* data, size_t dataSize,
                             vk::SamplerAddressMode addr, vk::Filter mag, vk::Filter minFilter,
                             vk::ImageView& outView, vk::Sampler& outSampler,
                             vk::Image& outImage, vk::DeviceMemory& outMem) {
    vk::ImageCreateInfo ici{};
    ici.setImageType(vk::ImageType::e2D)
       .setFormat(fmt)
       .setExtent({w, h, 1})
       .setMipLevels(1).setArrayLayers(1)
       .setSamples(vk::SampleCountFlagBits::e1)
       .setTiling(vk::ImageTiling::eOptimal)
       .setUsage(vk::ImageUsageFlagBits::eTransferDst | vk::ImageUsageFlagBits::eSampled)
       .setSharingMode(vk::SharingMode::eExclusive);
    outImage = ctx_.device.createImage(ici);

    vk::MemoryRequirements req = ctx_.device.getImageMemoryRequirements(outImage);
    vk::MemoryAllocateInfo ai{};
    ai.setAllocationSize(req.size)
     .setMemoryTypeIndex(ctx_.findMemoryType(req.memoryTypeBits, vk::MemoryPropertyFlagBits::eDeviceLocal));
    outMem = ctx_.device.allocateMemory(ai);
    ctx_.device.bindImageMemory(outImage, outMem, 0);

    // Stage the pixels through a host-visible buffer.
    vk::Buffer staging = ctx_.createBuffer(
        dataSize, vk::BufferUsageFlagBits::eTransferSrc,
        vk::MemoryPropertyFlagBits::eHostVisible | vk::MemoryPropertyFlagBits::eHostCoherent,
        data, dataSize);

    vk::CommandBuffer cmd = ctx_.device.allocateCommandBuffers(
        vk::CommandBufferAllocateInfo{ctx_.commandPool, vk::CommandBufferLevel::ePrimary, 1})[0];
    cmd.begin(vk::CommandBufferBeginInfo{vk::CommandBufferUsageFlagBits::eOneTimeSubmit});

    vk::ImageMemoryBarrier toDst{};
    toDst.setOldLayout(vk::ImageLayout::eUndefined)
         .setNewLayout(vk::ImageLayout::eTransferDstOptimal)
         .setSrcQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
         .setDstQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
         .setImage(outImage)
         .setSubresourceRange({vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1});
    cmd.pipelineBarrier(vk::PipelineStageFlagBits::eTopOfPipe, vk::PipelineStageFlagBits::eTransfer,
                        {}, {}, {}, toDst);

    vk::BufferImageCopy copy{};
    copy.setBufferOffset(0)
        .setImageSubresource({vk::ImageAspectFlagBits::eColor, 0, 0, 1})
        .setImageOffset({0, 0, 0})
        .setImageExtent({w, h, 1});
    cmd.copyBufferToImage(staging, outImage, vk::ImageLayout::eTransferDstOptimal, copy);

    vk::ImageMemoryBarrier toRead{};
    toRead.setOldLayout(vk::ImageLayout::eTransferDstOptimal)
          .setNewLayout(vk::ImageLayout::eShaderReadOnlyOptimal)
          .setSrcQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
          .setDstQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
          .setImage(outImage)
          .setSubresourceRange({vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1});
    cmd.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer, vk::PipelineStageFlagBits::eFragmentShader,
                        {}, {}, {}, toRead);

    cmd.end();
    ctx_.submitAndWait({cmd});
    ctx_.device.freeCommandBuffers(ctx_.commandPool, {cmd});
    vk::DeviceMemory stagingMem = ctx_.getBufferMemory(staging);
    ctx_.destroyBuffer(staging);
    ctx_.device.freeMemory(stagingMem);

    vk::ImageViewCreateInfo vi{};
    vi.setImage(outImage).setViewType(vk::ImageViewType::e2D).setFormat(fmt)
      .setSubresourceRange({vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1});
    outView = ctx_.device.createImageView(vi);

    vk::SamplerCreateInfo si{};
    si.setMagFilter(mag).setMinFilter(minFilter)
      .setAddressModeU(addr).setAddressModeV(addr).setAddressModeW(addr)
      .setMipmapMode(vk::SamplerMipmapMode::eNearest)
      .setMinLod(0.0f).setMaxLod(0.0f)
      .setBorderColor(vk::BorderColor::eFloatOpaqueWhite);
    outSampler = ctx_.device.createSampler(si);
    return true;
}

void Engine::createDefaultTexture() {
    uint8_t white[4] = {255, 255, 255, 255};
    createTexture2D(1, 1, vk::Format::eR8G8B8A8Unorm, white, sizeof(white),
                    vk::SamplerAddressMode::eRepeat, vk::Filter::eLinear, vk::Filter::eLinear,
                    defaultTexView_, defaultSampler_, defaultTexImage_, defaultTexMem_);
}

bool Engine::makeCheckerTexture(uint32_t cells, vk::ImageView& outView, vk::Sampler& outSampler,
                                glm::vec3 a, glm::vec3 b) {
    uint32_t res = cells * 8; // 8 px per cell
    std::vector<uint8_t> px(res * res * 4);
    auto toByte = [](float c) { return static_cast<uint8_t>(std::clamp(c, 0.0f, 1.0f) * 255.0f); };
    for (uint32_t y = 0; y < res; y++) {
        for (uint32_t x = 0; x < res; x++) {
            bool on = ((x / 8) + (y / 8)) % 2 == 0;
            glm::vec3 c = on ? a : b;
            uint8_t* p = &px[(y * res + x) * 4];
            p[0] = toByte(c.r); p[1] = toByte(c.g); p[2] = toByte(c.b); p[3] = 255;
        }
    }
    vk::Image img{}; vk::DeviceMemory mem{};
    return createTexture2D(res, res, vk::Format::eR8G8B8A8Unorm, px.data(), px.size(),
                           vk::SamplerAddressMode::eRepeat, vk::Filter::eLinear, vk::Filter::eLinear,
                           outView, outSampler, img, mem);
}

// ---------------------------------------------------------------------------
// Depth
// ---------------------------------------------------------------------------

vk::Format Engine::findSupportedFormat(const std::vector<vk::Format>& candidates, vk::FormatFeatureFlags feats) {
    for (auto f : candidates) {
        auto fp = ctx_.physical.getFormatProperties(f);
        if ((fp.optimalTilingFeatures & feats) == feats) return f;
    }
    return candidates[0];
}

void Engine::createDepthResources(uint32_t w, uint32_t h, vk::Format& outFormat) {
    depthFormat_ = findSupportedFormat(
        {vk::Format::eD32Sfloat, vk::Format::eD24UnormS8Uint, vk::Format::eD32SfloatS8Uint},
        vk::FormatFeatureFlagBits::eDepthStencilAttachment);
    outFormat = depthFormat_;
    depthW_ = w; depthH_ = h;

    vk::ImageCreateInfo ici{};
    ici.setImageType(vk::ImageType::e2D)
       .setFormat(depthFormat_)
       .setExtent({w, h, 1})
       .setMipLevels(1).setArrayLayers(1)
       .setSamples(vk::SampleCountFlagBits::e1)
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
}

// ---------------------------------------------------------------------------
// Render pass / pipeline / framebuffers
// ---------------------------------------------------------------------------

void Engine::createRenderPass(vk::Format colorFormat) {
    std::array<vk::AttachmentDescription, 2> attachments{{
        vk::AttachmentDescription{}
            .setFormat(colorFormat)
            .setSamples(vk::SampleCountFlagBits::e1)
            .setLoadOp(vk::AttachmentLoadOp::eClear)
            .setStoreOp(vk::AttachmentStoreOp::eStore)
            .setInitialLayout(vk::ImageLayout::eUndefined)
            .setFinalLayout(ctx_.headless ? vk::ImageLayout::eTransferSrcOptimal
                                          : vk::ImageLayout::ePresentSrcKHR),
        vk::AttachmentDescription{}
            .setFormat(depthFormat_)
            .setSamples(vk::SampleCountFlagBits::e1)
            .setLoadOp(vk::AttachmentLoadOp::eClear)
            .setStoreOp(vk::AttachmentStoreOp::eDontCare)
            .setInitialLayout(vk::ImageLayout::eUndefined)
            .setFinalLayout(vk::ImageLayout::eUndefined),
    }};

    std::array<vk::AttachmentReference, 2> refs{{
        {0, vk::ImageLayout::eColorAttachmentOptimal},
        {1, vk::ImageLayout::eDepthStencilAttachmentOptimal},
    }};

    vk::SubpassDescription subpass{};
    subpass.setPipelineBindPoint(vk::PipelineBindPoint::eGraphics)
           .setColorAttachments(refs[0])
           .setPDepthStencilAttachment(&refs[1]);

    vk::RenderPassCreateInfo rci{};
    rci.setAttachments(attachments).setSubpasses(subpass);
    renderPass_ = ctx_.device.createRenderPass(rci);
}

void Engine::createGraphicsPipeline(vk::Format colorFormat, vk::Format depthFormat) {
    auto vertBytes = readFileBytes(std::string(VKENGINE_SHADER_DIR) + "/mesh.vert.spv");
    auto fragBytes = readFileBytes(std::string(VKENGINE_SHADER_DIR) + "/mesh.frag.spv");
    if (vertBytes.empty() || fragBytes.empty()) {
        std::cerr << "[engine] missing SPIR-V; build shaders first\n";
        return;
    }
    // SPIR-V is a stream of 32-bit little-endian words: reinterpret the raw bytes.
    // (Building vector<uint32_t> from char iterators would widen each byte into its
    // own word, corrupting the module and failing pipeline creation.)
    std::vector<uint32_t> vertCode(vertBytes.size() / sizeof(uint32_t));
    std::memcpy(vertCode.data(), vertBytes.data(), vertCode.size() * sizeof(uint32_t));
    std::vector<uint32_t> fragCode(fragBytes.size() / sizeof(uint32_t));
    std::memcpy(fragCode.data(), fragBytes.data(), fragCode.size() * sizeof(uint32_t));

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
    std::array<vk::VertexInputAttributeDescription, 3> attrs{{
        vk::VertexInputAttributeDescription{}.setLocation(0).setBinding(0)
            .setFormat(vk::Format::eR32G32B32Sfloat).setOffset(offsetof(Vertex, pos)),
        vk::VertexInputAttributeDescription{}.setLocation(1).setBinding(0)
            .setFormat(vk::Format::eR32G32B32Sfloat).setOffset(offsetof(Vertex, normal)),
        vk::VertexInputAttributeDescription{}.setLocation(2).setBinding(0)
            .setFormat(vk::Format::eR32G32Sfloat).setOffset(offsetof(Vertex, uv)),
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
    ms.setRasterizationSamples(vk::SampleCountFlagBits::e1);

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

void Engine::createFramebuffers(vk::Format colorFormat) {
    // Windowed: one framebuffer per swapchain image.
    for (auto view : swapchainViews_) {
        std::array<vk::ImageView, 2> attachments{view, depthView_};
        vk::FramebufferCreateInfo fi{};
        fi.setRenderPass(renderPass_)
          .setAttachments(attachments)
          .setWidth(swapchainExtent_.width)
          .setHeight(swapchainExtent_.height)
          .setLayers(1);
        swapchainFbs_.push_back(ctx_.device.createFramebuffer(fi));
    }
}

// ---------------------------------------------------------------------------
// Swapchain (windowed) / offscreen (headless)
// ---------------------------------------------------------------------------

void Engine::createSwapchain() {
    auto caps = ctx_.physical.getSurfaceCapabilitiesKHR(surface_, dispatch_);
    auto formats = ctx_.physical.getSurfaceFormatsKHR(surface_, dispatch_);
    auto modes = ctx_.physical.getSurfacePresentModesKHR(surface_, dispatch_);
    if (formats.empty() || modes.empty()) {
        std::cerr << "[engine] surface has no formats/present modes\n";
        return;
    }

    // Prefer a non-sRGB format: the fragment shader already gamma-encodes, so an
    // sRGB target would double-convert. Fall back to the first concrete format.
    swapchainFormat_ = vk::Format::eB8G8R8A8Unorm;
    {
        bool offered = false;
        for (auto& f : formats)
            if (f.format == swapchainFormat_) { offered = true; break; }
        if (!offered) {
            for (auto& f : formats)
                if (f.format != vk::Format::eUndefined) { swapchainFormat_ = f.format; break; }
        }
    }

    vk::PresentModeKHR presentMode = vk::PresentModeKHR::eFifo;
    for (auto m : modes) if (m == vk::PresentModeKHR::eMailbox) { presentMode = m; break; }

    swapchainExtent_.width = caps.currentExtent.width;
    swapchainExtent_.height = caps.currentExtent.height;
    if (swapchainExtent_.width == 0xFFFFFFFFu) swapchainExtent_.width = cfg_.width;
    if (swapchainExtent_.height == 0xFFFFFFFFu) swapchainExtent_.height = cfg_.height;
    swapchainExtent_.width = std::clamp(swapchainExtent_.width, caps.minImageExtent.width, caps.maxImageExtent.width);
    swapchainExtent_.height = std::clamp(swapchainExtent_.height, caps.minImageExtent.height, caps.maxImageExtent.height);

    uint32_t minCount = std::max(2u, caps.minImageCount);
    uint32_t imgCount = caps.maxImageCount > 0 ? std::min(minCount, caps.maxImageCount) : minCount;

    swapchainColorSpace_ = caps.currentTransform == vk::SurfaceTransformFlagBitsKHR::eIdentity
                               ? vk::ColorSpaceKHR::eSrgbNonlinear
                               : vk::ColorSpaceKHR::eSrgbNonlinear;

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

    if (ctx_.graphicsFamily != ctx_.presentFamily) {
        std::array<uint32_t, 2> fams{ctx_.graphicsFamily, ctx_.presentFamily};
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

void Engine::createOffscreen() {
    // Color target.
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

    // Host-visible readback buffer.
    size_t pixels = static_cast<size_t>(cfg_.width) * cfg_.height * 4;
    readbackBuffer_ = ctx_.createBuffer(
        pixels, vk::BufferUsageFlagBits::eTransferDst,
        vk::MemoryPropertyFlagBits::eHostVisible | vk::MemoryPropertyFlagBits::eHostCoherent);
    headlessPixels_.resize(pixels);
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

    for (auto& m : meshes_) {
        cmd.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, pipelineLayout_, 1,
                               std::array<vk::DescriptorSet, 1>{m->descriptorSet()}, {});
        cmd.bindVertexBuffers(0, std::array<vk::Buffer, 1>{m->vertexBuffer()}, {0});
        cmd.bindIndexBuffer(m->indexBuffer(), 0, vk::IndexType::eUint32);
        cmd.drawIndexed(m->indexCount(), 1, 0, 0, 0);
    }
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

    vk::Format depthFormat;
    createDepthResources(cfg_.width, cfg_.height, depthFormat);
    createRenderPass(kOffscreenFormat);
    createGraphicsPipeline(kOffscreenFormat, depthFormat);

    std::array<vk::ImageView, 2> attachments{offscreenColorView_, depthView_};
    vk::FramebufferCreateInfo fi{};
    fi.setRenderPass(renderPass_)
      .setAttachments(attachments)
      .setWidth(cfg_.width).setHeight(cfg_.height).setLayers(1);
    offscreenFb_ = ctx_.device.createFramebuffer(fi);

    std::cout << "[engine] headless init ok (" << cfg_.width << "x" << cfg_.height << ")\n";
    return true;
}

bool Engine::initWindowed(GLFWwindow* window, const EngineConfig& cfg) {
    cfg_ = cfg;
    cfg_.headless = false;
    camera_.setPosition(35.0f, 28.0f, 7.5f);

    uint32_t glfwExtCount = 0;
    const char** glfwExts = glfwGetRequiredInstanceExtensions(&glfwExtCount);
    std::vector<const char*> exts(glfwExts, glfwExts + glfwExtCount);

    ContextInit ci;
    ci.appName = "vkengine";
    ci.extraInstanceExts = exts;
    if (!ctx_.createInstance(ci)) return false;

    // glfwCreateWindowSurface returns a VkResult (VK_SUCCESS). It fills a raw
    // VkSurfaceKHR; vk::SurfaceKHR native interop is explicit, so wrap the result.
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

    vk::Format depthFormat;
    createDepthResources(swapchainExtent_.width, swapchainExtent_.height, depthFormat);
    createRenderPass(swapchainFormat_);
    createGraphicsPipeline(swapchainFormat_, depthFormat);
    createFramebuffers(swapchainFormat_);

    // Per-image command buffers + in-flight fences/semaphores.
    maxFramesInFlight_ = std::max(2u, static_cast<uint32_t>(swapchainImages_.size()));
    windowCmdBuffers_.resize(swapchainImages_.size());
    vk::CommandBufferAllocateInfo cai{};
    cai.setCommandPool(ctx_.commandPool)
       .setLevel(vk::CommandBufferLevel::ePrimary)
       .setCommandBufferCount(static_cast<uint32_t>(swapchainImages_.size()));
    windowCmdBuffers_ = ctx_.device.allocateCommandBuffers(cai);

    inFlightFences_.resize(maxFramesInFlight_);
    for (auto& f : inFlightFences_) f = ctx_.device.createFence(vk::FenceCreateInfo{vk::FenceCreateFlagBits::eSignaled});
    imageAvailableSemaphore_ = ctx_.device.createSemaphore(vk::SemaphoreCreateInfo{});
    presentSemaphore_ = ctx_.device.createSemaphore(vk::SemaphoreCreateInfo{});

    std::cout << "[engine] windowed init ok (" << swapchainExtent_.width << "x" << swapchainExtent_.height
              << ", " << swapchainImages_.size() << " images)\n";
    return true;
}

void Engine::shutdown() {
    if (shutdownDone_) return;
    shutdownDone_ = true;
    if (!ctx_.device) return;
    ctx_.device.waitIdle();

    for (auto& m : meshes_) m->destroy();
    meshes_.clear();

    if (pipeline_) ctx_.device.destroyPipeline(pipeline_);
    if (renderPass_) ctx_.device.destroyRenderPass(renderPass_);
    if (pipelineLayout_) ctx_.device.destroyPipelineLayout(pipelineLayout_);
    if (sceneSetLayout_) ctx_.device.destroyDescriptorSetLayout(sceneSetLayout_);
    if (objectSetLayout_) ctx_.device.destroyDescriptorSetLayout(objectSetLayout_);
    if (descriptorPool_) ctx_.device.destroyDescriptorPool(descriptorPool_);

    if (sceneUBO_) {
        vk::DeviceMemory m = ctx_.getBufferMemory(sceneUBO_);
        if (sceneUBOMapped_) { ctx_.device.unmapMemory(m); sceneUBOMapped_ = nullptr; }
        ctx_.destroyBuffer(sceneUBO_);
        ctx_.device.freeMemory(m);
    }

    if (defaultTexView_) ctx_.device.destroyImageView(defaultTexView_);
    if (defaultTexImage_) ctx_.device.destroyImage(defaultTexImage_);
    if (defaultTexMem_) ctx_.device.freeMemory(defaultTexMem_);
    if (defaultSampler_) ctx_.device.destroySampler(defaultSampler_);

    if (depthView_) ctx_.device.destroyImageView(depthView_);
    if (depthImage_) ctx_.device.destroyImage(depthImage_);
    if (depthMemory_) ctx_.device.freeMemory(depthMemory_);

    if (offscreenFb_) ctx_.device.destroyFramebuffer(offscreenFb_);
    if (offscreenColorView_) ctx_.device.destroyImageView(offscreenColorView_);
    if (offscreenColor_) ctx_.device.destroyImage(offscreenColor_);
    if (offscreenColorMem_) ctx_.device.freeMemory(offscreenColorMem_);
    if (readbackBuffer_) {
        vk::DeviceMemory m = ctx_.getBufferMemory(readbackBuffer_);
        ctx_.destroyBuffer(readbackBuffer_);
        if (m) ctx_.device.freeMemory(m);
    }

    for (auto fb : swapchainFbs_) ctx_.device.destroyFramebuffer(fb);
    for (auto v : swapchainViews_) ctx_.device.destroyImageView(v);
    for (auto f : inFlightFences_) ctx_.device.destroyFence(f);
    if (imageAvailableSemaphore_) ctx_.device.destroySemaphore(imageAvailableSemaphore_);
    if (presentSemaphore_) ctx_.device.destroySemaphore(presentSemaphore_);
    if (swapchain_) ctx_.device.destroySwapchainKHR(swapchain_, nullptr, dispatch_);

    if (surface_) ctx_.instance.destroySurfaceKHR(surface_, nullptr, dispatch_);
}

// ---------------------------------------------------------------------------
// Scene / render
// ---------------------------------------------------------------------------

Mesh* Engine::addMesh(const std::vector<Vertex>& verts, const std::vector<uint32_t>& indices,
                      vk::ImageView texView, vk::Sampler texSampler) {
    auto mesh = std::make_unique<Mesh>();
    MeshInitInfo mi{};
    mi.ctx = &ctx_;
    mi.descriptorPool = descriptorPool_;
    mi.objectSetLayout = objectSetLayout_;
    mi.textureView = texView;
    mi.sampler = texSampler;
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

    // Make the color target readable, then copy it into the readback buffer.
    vk::ImageMemoryBarrier barrier{};
    barrier.setOldLayout(vk::ImageLayout::eTransferSrcOptimal)
           .setNewLayout(vk::ImageLayout::eTransferSrcOptimal)
           .setSrcAccessMask(vk::AccessFlagBits::eTransferWrite)
           .setDstAccessMask(vk::AccessFlagBits::eTransferRead)
           .setSrcQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
           .setDstQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
           .setImage(offscreenColor_)
           .setSubresourceRange({vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1});
    cmd.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer, vk::PipelineStageFlagBits::eTransfer,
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
    uint32_t fenceIdx = currentFrame_;
    (void)ctx_.device.waitForFences(inFlightFences_[fenceIdx], VK_TRUE, UINT64_MAX);
    ctx_.device.resetFences(inFlightFences_[fenceIdx]);

    auto acquire = ctx_.device.acquireNextImageKHR(swapchain_, UINT64_MAX, imageAvailableSemaphore_,
                                                   vk::Fence{}, dispatch_);
    uint32_t imageIndex = acquire.value;

    vk::CommandBuffer cmd = windowCmdBuffers_[imageIndex];
    ctx_.device.resetCommandPool(ctx_.commandPool, vk::CommandPoolResetFlagBits::eReleaseResources);
    recordCommandBuffer(cmd, swapchainFbs_[imageIndex], swapchainExtent_);

    updateSceneUBO();

    std::array<vk::Semaphore, 1> waitSem{imageAvailableSemaphore_};
    std::array<vk::Semaphore, 1> signalSem{presentSemaphore_};
    std::array<vk::PipelineStageFlags, 1> waitStage{vk::PipelineStageFlagBits::eColorAttachmentOutput};
    std::array<vk::CommandBuffer, 1> cmds{cmd};
    vk::SubmitInfo si{};
    si.setWaitSemaphores(waitSem).setWaitDstStageMask(waitStage)
      .setCommandBuffers(cmds)
      .setSignalSemaphores(signalSem);
    ctx_.graphicsQueue.submit(si, inFlightFences_[fenceIdx]);

    std::array<vk::SwapchainKHR, 1> sw{swapchain_};
    std::array<uint32_t, 1> idx{imageIndex};
    vk::PresentInfoKHR pi{};
    pi.setWaitSemaphores(signalSem)
      .setSwapchainCount(1).setPSwapchains(sw.data()).setPImageIndices(idx.data());
    (void)ctx_.presentQueue.presentKHR(pi, dispatch_);

    currentFrame_ = (currentFrame_ + 1) % maxFramesInFlight_;
}

} // namespace vkeng