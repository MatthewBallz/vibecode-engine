#include "Engine.h"
#include "DemoScene.h"
#include "Editor.h"
#include <GLFW/glfw3.h>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

// Exactly one TU defines the stb_image_write implementation (for PNG output).
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

namespace {

bool fileExists(const std::string& path) {
    std::ifstream f(path);
    return f.good();
}

// Resolve the photograph path. An explicit --photo wins; otherwise the
// build-time asset dir is tried, then the CWD-relative path. Because the image
// is read from disk at startup, replacing the file and re-running picks up the
// change with no recompilation.
std::string resolvePhotoPath(const std::string& cliArg) {
    if (!cliArg.empty()) return cliArg;
    const std::string baked = std::string(VKENGINE_ASSET_DIR) + "/textures/andrey.png";
    if (fileExists(baked)) return baked;
    const char* rel = "assets/textures/andrey.png";
    if (fileExists(rel)) return rel;
    return baked; // missing -> DemoScene warns and skips the picture
}

// Resolve the photo companion card (shown in Play mode). Same lookup order as
// the framed photo: explicit --follower, baked asset dir, CWD-relative assets.
std::string resolveFollowerPath(const std::string& cliArg) {
    if (!cliArg.empty()) return cliArg;
    const std::string baked = std::string(VKENGINE_ASSET_DIR) + "/textures/follower.png";
    if (fileExists(baked)) return baked;
    const char* rel = "assets/textures/follower.png";
    if (fileExists(rel)) return rel;
    return baked; // missing -> Editor warns and disables the companion
}

void writePPM(const std::string& path, uint32_t w, uint32_t h, const std::vector<uint8_t>& bgra) {
    std::ofstream f(path, std::ios::binary);
    if (!f) { std::cerr << "[demo] cannot write " << path << "\n"; return; }
    f << "P6\n" << w << " " << h << "\n255\n";
    for (size_t i = 0; i < bgra.size(); i += 4) {
        f.put(static_cast<char>(bgra[i + 2])); // R
        f.put(static_cast<char>(bgra[i + 1])); // G
        f.put(static_cast<char>(bgra[i + 0])); // B
    }
}

// headlessPixels_ are BGRA (the offscreen target is B8G8R8A8). Emit PNG (via
// stb, RGBA) or PPM depending on the output extension.
void writeImage(const std::string& path, uint32_t w, uint32_t h, const std::vector<uint8_t>& bgra) {
    const bool ppm = path.size() >= 4 && path.compare(path.size() - 4, 4, ".ppm") == 0;
    if (ppm) { writePPM(path, w, h, bgra); return; }

    std::vector<uint8_t> rgba(bgra.size());
    for (size_t i = 0; i < bgra.size(); i += 4) {
        rgba[i + 0] = bgra[i + 2];
        rgba[i + 1] = bgra[i + 1];
        rgba[i + 2] = bgra[i + 0];
        rgba[i + 3] = bgra[i + 3];
    }
    if (!stbi_write_png(path.c_str(), static_cast<int>(w), static_cast<int>(h), 4,
                        rgba.data(), static_cast<int>(w) * 4))
        std::cerr << "[demo] stb_image_write failed for " << path << "\n";
}

} // namespace

int main(int argc, char** argv) {
    std::string outPath = "frame.png";
    std::string photoArg;
    std::string followerArg;
    std::string shaderDir;
    uint32_t width = 2560, height = 1440, frames = 1;
    double animDeg = 0.0; // headless: orbit the camera this many degrees per frame
    bool headless = false, editorCheck = false, playStart = false;
    enum class View { Gallery, Pair, Bird, Astronaut, Kitten, Cyborg };
    View view = View::Gallery;
    bool fullscreen = false;
    bool smokeTest = false; // windowed: render, resize, render, exit (self-check)

    for (int i = 1; i < argc; i++) {
        const std::string a = argv[i];
        auto next = [&]() -> const char* { return (i + 1 < argc) ? argv[++i] : nullptr; };
        if (a == "--headless")          headless = true;
        else if (a == "--editor-check") editorCheck = headless = true;
        else if (a == "--out")        { if (auto v = next()) outPath = v; }
        else if (a == "--width")      { if (auto v = next()) width = static_cast<uint32_t>(std::strtoul(v, nullptr, 10)); }
        else if (a == "--height")     { if (auto v = next()) height = static_cast<uint32_t>(std::strtoul(v, nullptr, 10)); }
        else if (a == "--frames")     { if (auto v = next()) frames = static_cast<uint32_t>(std::strtoul(v, nullptr, 10)); }
        else if (a == "--photo")      { if (auto v = next()) photoArg = v; }
        else if (a == "--follower")   { if (auto v = next()) followerArg = v; }
        else if (a == "--play")       playStart = true;
        else if (a == "--shader-dir") { if (auto v = next()) shaderDir = v; }
        else if (a == "--animate")    { if (auto v = next()) animDeg = std::strtod(v, nullptr); }
        else if (a == "--close-up")   view = View::Pair;
        else if (a == "--bird")       view = View::Bird;
        else if (a == "--astronaut")  view = View::Astronaut;
        else if (a == "--kitten")     view = View::Kitten;
        else if (a == "--cyborg")     view = View::Cyborg;
        else if (a == "--fullscreen") fullscreen = true;
        else if (a == "--smoke-test") smokeTest = true;
    }
    if (frames == 0) frames = 1;

    vkeng::Engine engine;
    if (!shaderDir.empty()) engine.setShaderDirectory(shaderDir);

    vkeng::EngineConfig cfg;
    cfg.width = width;
    cfg.height = height;

    vkeng::GalleryActors actors{};
    auto setupScene = [&] {
        actors = vkeng::buildDemoScene(engine, resolvePhotoPath(photoArg));
        if (view == View::Pair)
            engine.camera() = vkeng::Camera({-.04f, 1.735f, .2f}, 5.2f, 90.f, -6.5f, 14.f);
        else if (view == View::Bird)
            engine.camera() = vkeng::Camera({-2.38f, .88f, -.41f}, 2.45f, 99.f, 6.f, 26.f);
        else if (view == View::Astronaut)
            engine.camera() = vkeng::Camera({2.38f, .95f, -.41f}, 2.8f, 97.f, 5.f, 25.f);
        else if (view == View::Kitten)
            engine.camera() = vkeng::Camera({-1.14f, .535f, .66f}, 1.24f, 82.f, 9.f, 39.f);
        else if (view == View::Cyborg)
            engine.camera() = vkeng::Camera({1.14f, .523f, .66f}, 1.38f, 95.f, 5.f, 34.f);
    };

    if (headless) {
        if (!engine.initHeadless(cfg)) return 1;
        setupScene();
        const std::string followerPath = resolveFollowerPath(followerArg);
        if (editorCheck) {
            vkeng::Editor editor(engine, actors, followerPath);
            editor.selfCheck();
        } else if (playStart) {
            // Start directly in Play mode: the photo companion follows the
            // eye and the player logic settles before the first rendered frame.
            vkeng::Editor editor(engine, actors, followerPath);
            editor.startPlay();
            for (int i = 0; i < 8; i++)
                editor.update(1.f / 60.f);
        }
        for (uint32_t f = 0; f < frames; f++) {
            if (f > 0 && animDeg != 0.0)
                engine.camera().orbit(static_cast<float>(animDeg), 0.0f);
            engine.renderHeadlessFrame();
            writeImage(outPath, width, height, engine.headlessPixels());
        }
        std::cout << "[demo] wrote " << outPath << " (" << width << "x" << height
                  << ", " << frames << " frame(s))\n";
        return 0;
    }

    // ---- windowed ----
    if (!glfwInit()) { std::cerr << "[demo] glfwInit failed\n"; return 1; }
    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
    GLFWmonitor* monitor = fullscreen ? glfwGetPrimaryMonitor() : nullptr;
    if (monitor) {
        const auto* mode = glfwGetVideoMode(monitor);
        if (!mode) { glfwTerminate(); return 1; }
        cfg.width = width = static_cast<uint32_t>(mode->width);
        cfg.height = height = static_cast<uint32_t>(mode->height);
        glfwWindowHint(GLFW_REFRESH_RATE, mode->refreshRate);
    }
    GLFWwindow* window = glfwCreateWindow(static_cast<int>(width), static_cast<int>(height),
                                          "vkengine", monitor, nullptr);
    if (!window) { std::cerr << "[demo] window creation failed\n"; glfwTerminate(); return 1; }
    if (!engine.initWindowed(window, cfg)) {
        glfwDestroyWindow(window); glfwTerminate(); return 1;
    }
    setupScene();

    vkeng::Editor editor(engine, actors, resolveFollowerPath(followerArg));
    editor.attach(window);
    if (playStart)
        editor.startPlay();

    if (smokeTest) {
        // Automated windowed verification: render a few frames, resize the
        // window (exercising swapchain/depth recreation), render again, exit 0.
        int w0 = 0, h0 = 0;
        glfwGetWindowSize(window, &w0, &h0);
        for (int i = 0; i < 8; i++) { glfwPollEvents(); editor.update(.016f); engine.renderWindowedFrame(); }

        glfwSetWindowSize(window, static_cast<int>(width * 1.5f), static_cast<int>(height * 1.5f));
        for (int i = 0; i < 4; i++) glfwPollEvents(); // let the resize + callback land
        int w1 = 0, h1 = 0;
        glfwGetWindowSize(window, &w1, &h1);
        for (int i = 0; i < 8; i++) { glfwPollEvents(); editor.update(.016f); engine.renderWindowedFrame(); }

        std::cout << "[demo] windowed smoke test OK (window " << w0 << "x" << h0
                  << " -> " << w1 << "x" << h1 << ")\n";
        engine.shutdown();
        glfwDestroyWindow(window);
        glfwTerminate();
        return 0;
    }

    double last = glfwGetTime();
    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();
        double now = glfwGetTime();
        editor.update(static_cast<float>(now - last));
        last = now;
        engine.renderWindowedFrame();
    }

    engine.shutdown();
    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}