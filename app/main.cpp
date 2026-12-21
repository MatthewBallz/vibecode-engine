#include "Engine.h"
#include "DemoScene.h"
#include "Editor.h"
#include <SDL3/SDL.h>
#include <miniaudio.h>
#include <charconv>
#include <memory>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "stb_image_write.h"

namespace {

bool fileExists(const std::string &path) {
    std::ifstream f(path);
    return f.good();
}

// Resolve the photograph path. An explicit --photo wins; otherwise the
// build-time asset dir is tried, then the CWD-relative path. Because the image
// is read from disk at startup, replacing the file and re-running picks up the
// change with no recompilation.
std::string resolvePhotoPath(const std::string &cliArg) {
    if (!cliArg.empty())
        return cliArg;
    const std::string baked = std::string(VKENGINE_ASSET_DIR) + "/textures/andrey.png";
    if (fileExists(baked))
        return baked;
    const char *rel = "assets/textures/andrey.png";
    if (fileExists(rel))
        return rel;
    return baked; // missing -> DemoScene warns and skips the picture
}

void writePPM(const std::string &path, uint32_t w, uint32_t h, std::span<const uint8_t> bgra) {
    std::ofstream f(path, std::ios::binary);
    f.exceptions(std::ios::failbit | std::ios::badbit);
    f << "P6\n" << w << " " << h << "\n255\n";
    for (size_t i = 0; i < bgra.size(); i += 4) {
        f.put(static_cast<char>(bgra[i + 2])); // R
        f.put(static_cast<char>(bgra[i + 1])); // G
        f.put(static_cast<char>(bgra[i + 0])); // B
    }
}

// headlessPixels_ are BGRA (the offscreen target is B8G8R8A8). Emit PNG (via
// stb, RGBA) or PPM depending on the output extension.
void writeImage(const std::string &path, uint32_t w, uint32_t h, std::span<const uint8_t> bgra) {
    const bool ppm = path.size() >= 4 && path.compare(path.size() - 4, 4, ".ppm") == 0;
    if (ppm) {
        writePPM(path, w, h, bgra);
        return;
    }

    std::vector<uint8_t> rgba(bgra.size());
    for (size_t i = 0; i < bgra.size(); i += 4) {
        rgba[i + 0] = bgra[i + 2];
        rgba[i + 1] = bgra[i + 1];
        rgba[i + 2] = bgra[i + 0];
        rgba[i + 3] = bgra[i + 3];
    }
    if (!stbi_write_png(path.c_str(), static_cast<int>(w), static_cast<int>(h), 4, rgba.data(),
                        static_cast<int>(w) * 4))
        throw std::runtime_error("Cannot write " + path);
}

} // namespace

struct Platform {
    SDL_Window *window{};
    ~Platform() {
        if (window)
            SDL_DestroyWindow(window);
        SDL_Quit();
    }
};
struct Audio {
    ma_engine engine{};
    bool initialized = false;
    void play(const std::string &path) {
        if (ma_engine_init(nullptr, &engine) != MA_SUCCESS)
            throw std::runtime_error("Audio device unavailable");
        initialized = true;
        if (ma_engine_play_sound(&engine, path.c_str(), nullptr) != MA_SUCCESS)
            throw std::runtime_error("Cannot play " + path);
    }
    ~Audio() {
        if (initialized)
            ma_engine_uninit(&engine);
    }
};

int main(int argc, char **argv) try {
    std::string audio, model, importPath;
    bool emptyScene = false;
    std::string outPath = "frame.png";
    std::string photoArg;
    std::string shaderDir;
    uint32_t width = 2560, height = 1440, frames = 1;
    double animDeg = 0.0; // headless: orbit the camera this many degrees per frame
    bool headless = false, editorCheck = false;
    enum class View { Gallery, Pair, Bird, Astronaut, Kitten, Cyborg };
    View view = View::Gallery;
    bool fullscreen = false;
    bool smokeTest = false; // windowed: render, resize, render, exit (self-check)

    for (int i = 1; i < argc; i++) {
        const std::string a = argv[i];
        auto next = [&]() -> std::string {
            if (++i >= argc)
                throw std::invalid_argument("Missing value for " + a);
            return argv[i];
        };
        auto numeric = [&](auto &value) {
            auto str = next();
            auto [end, error] = std::from_chars(str.data(), str.data() + str.size(), value);
            if (error != std::errc{} || end != str.data() + str.size() || !std::isfinite(double(value)))
                throw std::invalid_argument("Invalid value for " + a);
        };
        if (a == "--headless")
            headless = true;
        else if (a == "--editor-check")
            editorCheck = headless = true;
        else if (a == "--out")
            outPath = next();
        else if (a == "--width")
            numeric(width);
        else if (a == "--height")
            numeric(height);
        else if (a == "--frames")
            numeric(frames);
        else if (a == "--photo")
            photoArg = next();
        else if (a == "--empty")
            emptyScene = true;
        else if (a == "--import")
            importPath = next();
        else if (a == "--model")
            model = next();
        else if (a == "--audio")
            audio = next();
        else if (a == "--shader-dir")
            shaderDir = next();
        else if (a == "--animate")
            numeric(animDeg);
        else if (a == "--close-up")
            view = View::Pair;
        else if (a == "--bird")
            view = View::Bird;
        else if (a == "--astronaut")
            view = View::Astronaut;
        else if (a == "--kitten")
            view = View::Kitten;
        else if (a == "--cyborg")
            view = View::Cyborg;
        else if (a == "--fullscreen")
            fullscreen = true;
        else if (a == "--smoke-test")
            smokeTest = true;
        else
            throw std::invalid_argument("Unknown option " + a);
    }
    if (!width || !height || width > 16384 || height > 16384 || uint64_t(width) * height > 67108864 ||
        !frames || std::abs(animDeg) > 36000)
        throw std::invalid_argument("Invalid dimensions, frame count or angle");
    if (headless && (smokeTest || !audio.empty()))
        throw std::invalid_argument("Audio and window smoke test require a window");
    if (!model.empty() &&
        SDL_strcasecmp(std::filesystem::path(model).extension().string().c_str(), ".blend") == 0) {
        if (!importPath.empty())
            throw std::invalid_argument("Use --import for a single Blender file");
        importPath = std::move(model);
        model.clear();
    }
    Platform platform;
    Audio sound;

    vkeng::Engine engine;
    if (!shaderDir.empty())
        engine.setShaderDirectory(shaderDir);

    vkeng::EngineConfig cfg;
    cfg.width = width;
    cfg.height = height;

    vkeng::Gallery gallery;

    auto setupScene = [&] {
        if (emptyScene) {
            gallery.photoPath = resolvePhotoPath(photoArg);
            gallery.modelPath = model;
            engine.camera() = vkeng::Camera({0, 1.18f, 0}, 4.24f, 90.f, 3.5f, 44.f);
        } else
            gallery = vkeng::buildDemoScene(engine, resolvePhotoPath(photoArg), model);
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
        engine.init(nullptr, cfg);
        setupScene();
        vkeng::Editor editor(engine, gallery, emptyScene);
        if (!importPath.empty() && !editorCheck) {
            editor.importNow(importPath);
        }
        if (editorCheck) {
            editor.selfCheck();
            engine.render();
            if (!importPath.empty()) {
                editor.checkImport(importPath);
                editor.update(.016f);
                engine.render();
            }
            editor.update(.016f);
        }
        for (uint32_t f = 0; f < frames; f++) {
            if (f && animDeg)
                engine.camera().orbit(float(animDeg), 0);
            engine.render();
        }
        writeImage(outPath, width, height, engine.pixels());
        std::cout << "Wrote " << outPath << " (" << width << "x" << height << ")\n";
        return 0;
    }
    if (!SDL_Init(SDL_INIT_VIDEO))
        throw std::runtime_error(SDL_GetError());
    auto flags = SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
    if (fullscreen)
        flags |= SDL_WINDOW_FULLSCREEN;
    platform.window = SDL_CreateWindow("vkengine", width, height, flags);
    if (!platform.window)
        throw std::runtime_error(SDL_GetError());
    engine.init(platform.window, cfg);
    setupScene();
    if (!audio.empty())
        sound.play(audio);
    vkeng::Editor editor(engine, gallery, emptyScene);
    editor.attach(platform.window);
    if (!importPath.empty())
        editor.importNow(importPath);
    auto last = SDL_GetTicksNS();
    unsigned rendered = 0;
    while (!editor.quitting) {
        SDL_Event event;
        while (SDL_PollEvent(&event))
            editor.event(event);
        if (editor.quitting)
            break;
        if (SDL_GetWindowFlags(platform.window) & SDL_WINDOW_MINIMIZED) {
            SDL_Delay(32);
            continue;
        }
        auto now = SDL_GetTicksNS();
        editor.update(float(now - last) * 1e-9f);
        last = now;
        engine.render();
        if (smokeTest) {
            if (++rendered == 8) {
                if (!SDL_SetWindowSize(platform.window, int(width + width / 2), int(height + height / 2)))
                    throw std::runtime_error(SDL_GetError());
                SDL_SyncWindow(platform.window);
                engine.resize();
            }
            if (rendered == 20) {
                std::cout << "SDL3 window smoke test OK, framebuffer " << engine.width() << "x"
                          << engine.height() << "\n";
                break;
            }
        }
    }
    return 0;
} catch (const std::exception &e) {
    std::cerr << "[vkengine] " << e.what() << '\n';
    return 1;
}
