#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace vkeng {

// A decoded image in memory: tightly packed RGBA8, top row first (stb order).
struct ImageData {
    std::vector<uint8_t> rgba; // width * height * 4
    uint32_t width = 0;
    uint32_t height = 0;
};

// Decode PNG / JPEG / BMP / TGA / ... from a file into RGBA8 via stb_image.
// Returns false (and logs the reason) if the file is missing or undecodable.
// The on-disk file is only ever read, never modified or transmitted.
bool loadImageFile(const std::string& path, ImageData& out);

} // namespace vkeng