#pragma once
#include <vulkan/vulkan.hpp>
#include <cstdint>

namespace vkeng {

class VulkanContext;

// Parameters controlling how a texture image + sampler are created.
struct TextureParams {
    // Pixel format. Use an _SRGB variant for color/albedo textures so the
    // sampler decodes sRGB -> linear hardware-side; lighting then runs in
    // linear space and the shader re-encodes for display.
    vk::Format format = vk::Format::eR8G8B8A8Srgb;

    // Generate a full mip chain (recommended for photographic textures).
    bool mipmaps = true;

    // Sampling. Trilinear (linear min + linear mipmap blend) by default.
    vk::Filter magFilter = vk::Filter::eLinear;
    vk::Filter minFilter = vk::Filter::eLinear;
    vk::SamplerMipmapMode mipmapMode = vk::SamplerMipmapMode::eLinear;
    vk::SamplerAddressMode addressMode = vk::SamplerAddressMode::eClampToEdge;
};

// RAII 2D texture: owns the image, its device memory, an image view and a
// sampler. Destroying the Texture releases all four. Created/owned by the
// Engine so lifetimes are unambiguous and nothing leaks.
class Texture {
public:
    Texture() = default;
    ~Texture();
    Texture(const Texture&) = delete;
    Texture& operator=(const Texture&) = delete;

    // Create from tightly-packed RGBA8 pixels (w*h*4 bytes). `mipmaps` and the
    // rest of the sampling setup come from `params`.
    bool createFromRGBA8(VulkanContext& ctx, uint32_t width, uint32_t height,
                         const void* rgba, const TextureParams& params);

    // Destroy GPU resources; idempotent. Called by the destructor.
    void destroy();

    vk::ImageView view() const { return view_; }
    vk::Sampler sampler() const { return sampler_; }
    uint32_t width() const { return width_; }
    uint32_t height() const { return height_; }
    uint32_t mipLevels() const { return mipLevels_; }
    vk::Format format() const { return format_; }
    bool valid() const { return view_ != vk::ImageView{}; }

private:
    // Upload the base level, then blit-generate the remaining mip levels.
    void uploadBaseLevel(VulkanContext& ctx, const void* rgba, size_t size);
    void generateMipmaps(VulkanContext& ctx);

    VulkanContext* ctx_ = nullptr;
    vk::Image image_{};
    vk::DeviceMemory memory_{};
    vk::ImageView view_{};
    vk::Sampler sampler_{};
    uint32_t width_ = 0;
    uint32_t height_ = 0;
    uint32_t mipLevels_ = 1;
    vk::Format format_ = vk::Format::eUndefined;
    bool destroyed_ = false;
};

// Number of mip levels for a w*h image: enough that every level stays >= 1x1.
uint32_t computeMipLevels(uint32_t width, uint32_t height);

} // namespace vkeng