#pragma once
#include <string>

namespace vkeng {
class Engine;

// Builds the demo scene on top of an initialized Engine: a checkered ground
// plane, a red cube, a blue sphere, and a framed 16:9 photograph loaded from
// `photoPath` standing behind them and facing the default camera. The original
// objects are preserved; the photo is optional (the scene still builds if the
// file is missing).
void buildDemoScene(Engine& engine, const std::string& photoPath);
}