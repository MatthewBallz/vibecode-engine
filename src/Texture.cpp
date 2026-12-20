#include "Texture.h"
#include "VulkanContext.h"
#include <cstring>

namespace vkeng {

uint32_t computeMipLevels(uint32_t width, uint32_t height) {
    uint32_t minDim = width < height ? width : height;
    if (minDim == 0) return 1;
    // Levels until the smallest dimension would drop below 1: every level stays
    // >= 1x1, which is what Vulkan requires for a valid mip chain (works for
    // non-power-of-two sizes too).
    uint32_t levels = 1;
    for (uint32_t d = minDim; d > 1; d >>= 1) ++levels;
    return levels;
}

Texture::~Texture() { destroy(); }

bool Texture::createFromRGBA8(VulkanContext& ctx, uint32_t width, uint32_t height,
                              const void* rgba, const TextureParams& params) {
    if (!width || !height || !rgba) return false;
    ctx_ = &ctx;
    width_ = width;
    height_ = height;
    format_ = params.format;
    mipLevels_ = params.mipmaps ? computeMipLevels(width, height) : 1;

    const size_t byteSize = static_cast<size_t>(width) * height * 4;

    vk::ImageCreateInfo ici{};
    ici.setImageType(vk::ImageType::e2D)
       .setFormat(format_)
       .setExtent({width, height, 1})
       .setMipLevels(mipLevels_)
       .setArrayLayers(1)
       .setSamples(vk::SampleCountFlagBits::e1)
       .setTiling(vk::ImageTiling::eOptimal)
       .setUsage(vk::ImageUsageFlagBits::eTransferDst | vk::ImageUsageFlagBits::eTransferSrc |
                 vk::ImageUsageFlagBits::eSampled)
       .setSharingMode(vk::SharingMode::eExclusive);
    image_ = ctx.device.createImage(ici);

    vk::MemoryRequirements req = ctx.device.getImageMemoryRequirements(image_);
    vk::MemoryAllocateInfo ai{};
    ai.setAllocationSize(req.size)
     .setMemoryTypeIndex(ctx.findMemoryType(req.memoryTypeBits, vk::MemoryPropertyFlagBits::eDeviceLocal));
    memory_ = ctx.device.allocateMemory(ai);
    ctx.device.bindImageMemory(image_, memory_, 0);

    uploadBaseLevel(ctx, rgba, byteSize);
    if (mipLevels_ > 1) generateMipmaps(ctx);

    vk::ImageViewCreateInfo vi{};
    vi.setImage(image_).setViewType(vk::ImageViewType::e2D).setFormat(format_)
     .setSubresourceRange({vk::ImageAspectFlagBits::eColor, 0, mipLevels_, 0, 1});
    view_ = ctx.device.createImageView(vi);

    vk::SamplerCreateInfo si{};
    si.setMagFilter(params.magFilter).setMinFilter(params.minFilter)
      .setAddressModeU(params.addressMode).setAddressModeV(params.addressMode).setAddressModeW(params.addressMode)
      .setMipmapMode(params.mipmapMode)
      .setMinLod(0.0f).setMaxLod(static_cast<float>(mipLevels_ - 1))
      .setUnnormalizedCoordinates(VK_FALSE)
      .setCompareEnable(VK_FALSE)
      .setBorderColor(vk::BorderColor::eFloatOpaqueWhite);
    sampler_ = ctx.device.createSampler(si);
    return true;
}

void Texture::uploadBaseLevel(VulkanContext& ctx, const void* rgba, size_t size) {
    // Host-visible staging buffer filled from CPU memory.
    vk::Buffer staging = ctx.createBuffer(
        size, vk::BufferUsageFlagBits::eTransferSrc,
        vk::MemoryPropertyFlagBits::eHostVisible | vk::MemoryPropertyFlagBits::eHostCoherent);
    vk::DeviceMemory stagingMem = ctx.getBufferMemory(staging);
    if (void* p = ctx.device.mapMemory(stagingMem, 0, size)) {
        std::memcpy(p, rgba, size);
        ctx.device.unmapMemory(stagingMem);
    }

    vk::CommandBuffer cmd = ctx.device.allocateCommandBuffers(
        vk::CommandBufferAllocateInfo{ctx.commandPool, vk::CommandBufferLevel::ePrimary, 1})[0];
    cmd.begin(vk::CommandBufferBeginInfo{vk::CommandBufferUsageFlagBits::eOneTimeSubmit});

    // Base level: UNDEFINED -> TRANSFER_DST_OPTIMAL.
    vk::ImageMemoryBarrier toDst{};
    toDst.setOldLayout(vk::ImageLayout::eUndefined)
         .setNewLayout(vk::ImageLayout::eTransferDstOptimal)
         .setSrcQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
         .setDstQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
         .setImage(image_)
         .setSubresourceRange({vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1});
    cmd.pipelineBarrier(vk::PipelineStageFlagBits::eTopOfPipe, vk::PipelineStageFlagBits::eTransfer,
                        {}, {}, {}, toDst);

    vk::BufferImageCopy copy{};
    copy.setBufferOffset(0)
        .setImageSubresource({vk::ImageAspectFlagBits::eColor, 0, 0, 1})
        .setImageOffset({0, 0, 0})
        .setImageExtent({width_, height_, 1});
    cmd.copyBufferToImage(staging, image_, vk::ImageLayout::eTransferDstOptimal, copy);

    cmd.end();
    ctx.submitAndWait({cmd});
    ctx.device.freeCommandBuffers(ctx.commandPool, {cmd});

    ctx.destroyBuffer(staging);
    ctx.device.freeMemory(stagingMem);
}

void Texture::generateMipmaps(VulkanContext& ctx) {
    vk::CommandBuffer cmd = ctx.device.allocateCommandBuffers(
        vk::CommandBufferAllocateInfo{ctx.commandPool, vk::CommandBufferLevel::ePrimary, 1})[0];
    cmd.begin(vk::CommandBufferBeginInfo{vk::CommandBufferUsageFlagBits::eOneTimeSubmit});

    // Base level leaves uploadBaseLevel in TRANSFER_DST_OPTIMAL; make it a blit
    // source.
    {
        vk::ImageMemoryBarrier b{};
        b.setOldLayout(vk::ImageLayout::eTransferDstOptimal)
         .setNewLayout(vk::ImageLayout::eTransferSrcOptimal)
         .setSrcAccessMask(vk::AccessFlagBits::eTransferWrite)
         .setDstAccessMask(vk::AccessFlagBits::eTransferRead)
         .setSrcQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
         .setDstQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
         .setImage(image_)
         .setSubresourceRange({vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1});
        cmd.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer, vk::PipelineStageFlagBits::eTransfer,
                            {}, {}, {}, b);
    }

    for (uint32_t level = 1; level < mipLevels_; ++level) {
        const uint32_t srcLevel = level - 1;
        uint32_t srcW = width_ >> srcLevel, srcH = height_ >> srcLevel;
        uint32_t dstW = width_ >> level, dstH = height_ >> level;
        if (srcW == 0) srcW = 1;
        if (srcH == 0) srcH = 1;
        if (dstW == 0) dstW = 1;
        if (dstH == 0) dstH = 1;

        // Destination level: UNDEFINED -> TRANSFER_DST_OPTIMAL.
        vk::ImageMemoryBarrier toDst{};
        toDst.setOldLayout(vk::ImageLayout::eUndefined)
             .setNewLayout(vk::ImageLayout::eTransferDstOptimal)
             .setDstAccessMask(vk::AccessFlagBits::eTransferWrite)
             .setSrcQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
             .setDstQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
             .setImage(image_)
             .setSubresourceRange({vk::ImageAspectFlagBits::eColor, level, 1, 0, 1});
        cmd.pipelineBarrier(vk::PipelineStageFlagBits::eTopOfPipe, vk::PipelineStageFlagBits::eTransfer,
                            {}, {}, {}, toDst);

        vk::ImageBlit blit{};
        blit.setSrcSubresource({vk::ImageAspectFlagBits::eColor, srcLevel, 0, 1})
            .setSrcOffsets({vk::Offset3D{0, 0, 0}, vk::Offset3D{static_cast<int>(srcW), static_cast<int>(srcH), 1}})
            .setDstSubresource({vk::ImageAspectFlagBits::eColor, level, 0, 1})
            .setDstOffsets({vk::Offset3D{0, 0, 0}, vk::Offset3D{static_cast<int>(dstW), static_cast<int>(dstH), 1}});
        cmd.blitImage(image_, vk::ImageLayout::eTransferSrcOptimal,
                      image_, vk::ImageLayout::eTransferDstOptimal, 1, &blit, vk::Filter::eLinear);

        // Destination becomes the next level's source.
        vk::ImageMemoryBarrier toSrc{};
        toSrc.setOldLayout(vk::ImageLayout::eTransferDstOptimal)
             .setNewLayout(vk::ImageLayout::eTransferSrcOptimal)
             .setSrcAccessMask(vk::AccessFlagBits::eTransferWrite)
             .setDstAccessMask(vk::AccessFlagBits::eTransferRead)
             .setSrcQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
             .setDstQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
             .setImage(image_)
             .setSubresourceRange({vk::ImageAspectFlagBits::eColor, level, 1, 0, 1});
        cmd.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer, vk::PipelineStageFlagBits::eTransfer,
                            {}, {}, {}, toSrc);
    }

    // Every level: TRANSFER_SRC -> SHADER_READ_ONLY_OPTIMAL.
    {
        vk::ImageMemoryBarrier b{};
        b.setOldLayout(vk::ImageLayout::eTransferSrcOptimal)
         .setNewLayout(vk::ImageLayout::eShaderReadOnlyOptimal)
         .setSrcAccessMask(vk::AccessFlagBits::eTransferRead)
         .setDstAccessMask(vk::AccessFlagBits::eShaderRead)
         .setSrcQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
         .setDstQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
         .setImage(image_)
         .setSubresourceRange({vk::ImageAspectFlagBits::eColor, 0, mipLevels_, 0, 1});
        cmd.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer, vk::PipelineStageFlagBits::eFragmentShader,
                            {}, {}, {}, b);
    }

    cmd.end();
    ctx.submitAndWait({cmd});
    ctx.device.freeCommandBuffers(ctx.commandPool, {cmd});
}

void Texture::destroy() {
    if (destroyed_ || !ctx_ || !ctx_->device) return;
    destroyed_ = true;
    // Caller (Engine::shutdown) has already waited for the device to be idle.
    if (sampler_) { ctx_->device.destroySampler(sampler_); sampler_ = VK_NULL_HANDLE; }
    if (view_) { ctx_->device.destroyImageView(view_); view_ = VK_NULL_HANDLE; }
    if (image_) { ctx_->device.destroyImage(image_); image_ = VK_NULL_HANDLE; }
    if (memory_) { ctx_->device.freeMemory(memory_); memory_ = VK_NULL_HANDLE; }
    ctx_ = nullptr;
}

} // namespace vkeng