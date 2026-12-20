#pragma once
#include <string>

namespace vkeng {
class Engine;

// Build the character gallery with an optional framed reference image.
void buildDemoScene(Engine& engine, const std::string& photoPath);
}