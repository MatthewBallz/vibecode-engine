// Exactly one translation unit defines the stb_image implementation.
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

#include "ImageLoader.h"
#include <cstring>
#include <iostream>

namespace vkeng {

bool loadImageFile(const std::string& path, ImageData& out) {
    int w = 0, h = 0, channels = 0;
    // STBI_rgb_alpha coerces any source (gray/RGB/RGBA, 8/16-bit) to 8-bit RGBA.
    unsigned char* data = stbi_load(path.c_str(), &w, &h, &channels, STBI_rgb_alpha);
    if (!data) {
        const char* reason = stbi_failure_reason();
        std::cerr << "[image] failed to load '" << path << "': "
                  << (reason ? reason : "unknown error") << "\n";
        return false;
    }
    if (w <= 0 || h <= 0) {
        stbi_image_free(data);
        std::cerr << "[image] degenerate dimensions for '" << path << "'\n";
        return false;
    }
    out.width = static_cast<uint32_t>(w);
    out.height = static_cast<uint32_t>(h);
    out.rgba.resize(static_cast<size_t>(w) * h * 4);
    std::memcpy(out.rgba.data(), data, out.rgba.size());
    stbi_image_free(data);
    return true;
}

} // namespace vkeng