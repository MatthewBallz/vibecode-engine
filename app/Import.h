#pragma once
#include "Glb.h"

namespace vkeng {
struct ImportedModel {
    uint64_t id;
    Geometry geometry;
};
ImportedModel importFile(const std::filesystem::path &source);
Geometry readSnapshot(uint64_t id);
} // namespace vkeng
