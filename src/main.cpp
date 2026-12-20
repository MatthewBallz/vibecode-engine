#include "Engine.h"
#include "Mesh.h"
#include <GLFW/glfw3.h>
#include <glm/gtc/matrix_transform.hpp>
#include <iostream>
#include <fstream>
#include <string>
#include <cstdlib>

// B8G8R8A8 readback -> P6 PPM (RGB). Swaps the B/R channels.
static void writePPM(const std::string& path, uint32_t w, uint32_t h,
                     const std::vector<uint8_t>& bgra) {
    std::ofstream f(path, std::ios::binary);
    if (!f) { std::cerr << "[main] cannot write " << path << "\n"; return; }
    f << "P6\n" << w << " " << h << "\n255\n";
    for (size_t i = 0; i < bgra.size() / 4; i++) {
        f.put(bgra[i * 4 + 2]); // R
        f.put(bgra[i * 4 + 1]); // G
        f.put(bgra[i * 4 + 0]); // B
    }
}

static void buildDemoScene(vkeng::Engine& engine) {
    using namespace vkeng;

    // Ground: checker-textured plane, generated at final size (no scaling).
    vk::ImageView checkerView; vk::Sampler checkerSampler;
    engine.makeCheckerTexture(16, checkerView, checkerSampler);
    std::vector<Vertex> gv; std::vector<uint32_t> gi;
    Mesh::makePlane(gv, gi, 24.0f, 1);
    Mesh* ground = engine.addMesh(gv, gi, checkerView, checkerSampler);
    ground->setColor(glm::vec4(1.0f));
    ground->setMaterial(8.0f, 0.05f);

    // Cube sitting on the ground.
    std::vector<Vertex> cv; std::vector<uint32_t> ci;
    Mesh::makeCube(cv, ci, 1.6f);
    Mesh* cube = engine.addMesh(cv, ci, engine.defaultTextureView(), engine.defaultSampler());
    cube->setColor(glm::vec4(0.85f, 0.28f, 0.22f, 1.0f));
    cube->setMaterial(48.0f, 0.6f);
    cube->setModel(glm::translate(glm::mat4(1.0f), glm::vec3(-1.9f, 0.8f, 0.0f)));

    // Sphere beside it.
    std::vector<Vertex> sv; std::vector<uint32_t> si;
    Mesh::makeSphere(sv, si, 1.0f, 48, 32);
    Mesh* sphere = engine.addMesh(sv, si, engine.defaultTextureView(), engine.defaultSampler());
    sphere->setColor(glm::vec4(0.22f, 0.55f, 0.92f, 1.0f));
    sphere->setMaterial(64.0f, 0.85f);
    sphere->setModel(glm::translate(glm::mat4(1.0f), glm::vec3(1.9f, 1.0f, 0.4f)));

    engine.setLight(glm::vec3(0.45f, 0.9f, 0.4f),
                    glm::vec3(1.0f, 0.97f, 0.92f),
                    glm::vec3(0.20f, 0.22f, 0.28f));
    engine.camera().setTarget(glm::vec3(0.0f, 0.6f, 0.0f));
}

int main(int argc, char** argv) {
    std::string outPath = "frame.ppm";
    uint32_t width = 1280, height = 720;
    uint32_t frames = 1;
    bool headless = false;

    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "--headless") headless = true;
        else if (a == "--out" && i + 1 < argc) outPath = argv[++i];
        else if (a == "--width" && i + 1 < argc) width = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 10));
        else if (a == "--height" && i + 1 < argc) height = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 10));
        else if (a == "--frames" && i + 1 < argc) frames = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 10));
    }
    if (frames == 0) frames = 1;

    vkeng::Engine engine;
    vkeng::EngineConfig cfg;
    cfg.width = width;
    cfg.height = height;

    if (headless) {
        if (!engine.initHeadless(cfg)) return 1;
        buildDemoScene(engine);
        for (uint32_t f = 0; f < frames; f++) engine.renderHeadlessFrame();
        writePPM(outPath, width, height, engine.headlessPixels());
        std::cout << "[main] wrote " << outPath << " (" << width << "x" << height << ")\n";
        return 0;
    }

    // ---- windowed ----
    if (!glfwInit()) { std::cerr << "[main] glfwInit failed\n"; return 1; }
    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
    GLFWwindow* window = glfwCreateWindow(static_cast<int>(width), static_cast<int>(height),
                                          "vkengine", nullptr, nullptr);
    if (!window) { std::cerr << "[main] window creation failed\n"; glfwTerminate(); return 1; }
    glfwSetWindowUserPointer(window, &engine);

    if (!engine.initWindowed(window, cfg)) {
        glfwDestroyWindow(window); glfwTerminate(); return 1;
    }
    buildDemoScene(engine);

    glfwSetKeyCallback(window, [](GLFWwindow* w, int key, int, int action, int) {
        if (key == GLFW_KEY_ESCAPE && action == GLFW_PRESS)
            glfwSetWindowShouldClose(w, GLFW_TRUE);
    });
    glfwSetCursorPosCallback(window, [](GLFWwindow* w, double x, double y) {
        static double lx = 0, ly = 0; static bool first = true;
        auto* eng = static_cast<vkeng::Engine*>(glfwGetWindowUserPointer(w));
        if (first) { lx = x; ly = y; first = false; }
        if (glfwGetMouseButton(w, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS)
            eng->camera().orbit(static_cast<float>(x - lx) * 0.25f,
                                static_cast<float>(y - ly) * 0.25f);
        lx = x; ly = y;
    });
    glfwSetScrollCallback(window, [](GLFWwindow* w, double, double y) {
        auto* eng = static_cast<vkeng::Engine*>(glfwGetWindowUserPointer(w));
        eng->camera().zoom(static_cast<float>(y) * 0.1f);
    });

    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();
        engine.renderWindowedFrame();
    }

    engine.shutdown();
    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}