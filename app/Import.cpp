#include "Import.h"
#include <SDL3/SDL.h>
#include <chrono>
#include <fstream>
#include <memory>
#include <random>
#include <thread>

namespace vkeng {
namespace {
namespace fs = std::filesystem;
constexpr auto directory = "gallery.models";
fs::path snapshot(uint64_t id) { return fs::path(directory) / (std::to_string(id) + ".glb"); }
// A content key for local deduplication. Never use as an authenticity check.
uint64_t contentId(const fs::path &path) {
    std::ifstream in(path, std::ios::binary);
    uint64_t key = 14695981039346656037ull;
    char data[16384];
    while (in) {
        in.read(data, sizeof data);
        for (std::streamsize i = 0; i < in.gcount(); ++i)
            key = (key ^ static_cast<unsigned char>(data[i])) * 1099511628211ull;
    }
    if (!in.eof() || !key)
        throw std::runtime_error("Cannot read model snapshot");
    return key;
}
void exportBlend(const fs::path &source, const fs::path &dest) {
    auto src = source.string(), out = dest.string();
    auto *blender = SDL_getenv("VKENGINE_BLENDER");
    const char *args[] = {blender && *blender ? blender : "blender",
                          "--background",
                          "--factory-startup",
                          "--offline-mode",
                          "--disable-autoexec",
                          "-noaudio",
                          src.c_str(),
                          "--python-exit-code",
                          "1",
                          "--python",
                          VKENGINE_BLEND_SCRIPT,
                          "--",
                          out.c_str(),
                          nullptr};
    std::unique_ptr<SDL_Process, decltype(&SDL_DestroyProcess)> process(SDL_CreateProcess(args, false),
                                                                        SDL_DestroyProcess);
    if (!process)
        throw std::runtime_error(std::string("Cannot start Blender: ") + SDL_GetError());
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(120);
    int status = -1;
    while (!SDL_WaitProcess(process.get(), false, &status)) {
        if (std::chrono::steady_clock::now() > deadline) {
            SDL_KillProcess(process.get(), true);
            SDL_WaitProcess(process.get(), true, &status);
            throw std::runtime_error("Blender export timed out");
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
    }
    if (status != 0 || !fs::is_regular_file(dest))
        throw std::runtime_error("Blender export failed. Check Blender installation and console log.");
}
struct TempDirectory {
    fs::path path;
    ~TempDirectory() {
        std::error_code ec;
        fs::remove(path / "model.glb", ec);
        fs::remove(path, ec);
    }
};
} // namespace
ImportedModel importFile(const fs::path &source) {
    auto ext = source.extension().string();
    if (SDL_strcasecmp(ext.c_str(), ".blend") && SDL_strcasecmp(ext.c_str(), ".glb"))
        throw std::runtime_error("Expected a .blend or .glb model");
    if (!fs::is_regular_file(source))
        throw std::runtime_error("Model file not found");
    fs::create_directories(directory);
    auto dir = fs::absolute(directory) / (".import-" + std::to_string(std::random_device{}()));
    if (!fs::create_directory(dir))
        throw std::runtime_error("Cannot create import directory");
    TempDirectory cleanup{dir};
    auto tmp = dir / "model.glb";
    if (!SDL_strcasecmp(ext.c_str(), ".blend"))
        exportBlend(fs::absolute(source), tmp);
    else {
        if (fs::file_size(source) > 128 * 1024 * 1024)
            throw std::runtime_error("GLB exceeds 128 MiB");
        fs::copy_file(source, tmp);
    }
    auto geometry = loadGlb(tmp);
    auto id = contentId(tmp);
    auto final = snapshot(id);
    if (!fs::exists(final))
        fs::rename(tmp, final);
    else if (contentId(final) != id)
        throw std::runtime_error("Existing snapshot is damaged");
    SDL_Log("Imported %s: %zu vertices, %zu triangles, %zu base color textures", source.string().c_str(),
            geometry.vertices.size(), geometry.indices.size() / 3, geometry.images.size());
    return {id, std::move(geometry)};
}
Geometry readSnapshot(uint64_t id) {
    auto path = snapshot(id);
    if (!fs::is_regular_file(path) || fs::is_symlink(path) || fs::file_size(path) > 128 * 1024 * 1024 ||
        contentId(path) != id)
        throw std::runtime_error("Missing or damaged GLB in gallery.models");
    return loadGlb(path);
}
} // namespace vkeng
