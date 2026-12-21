#pragma once
#include "Scene.h"
#include "World.h"
#include <unordered_map>

namespace vkeng {
class Engine;
class Mesh;
struct Gallery {
    World world;
    std::string photoPath, modelPath;
    std::unordered_map<std::string, Mesh *> prototypes;
    std::unordered_map<std::string, std::vector<Bounds>> colliders;
    std::vector<uint64_t> shortcuts;
};
Gallery buildDemoScene(Engine &, const std::string &photoPath, const std::string &modelPath);
bool readGallery(std::istream &, const World &gallery, World &result);
} // namespace vkeng
