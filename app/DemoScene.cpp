#include "DemoScene.h"
#include "Engine.h"
#include "Mesh.h"
#include "Texture.h"
#include <glm/gtc/matrix_transform.hpp>
#include <cstdint>
#include <iostream>
#include <vector>

namespace {

// A rectangular picture frame: four border bars around a WxH image that lies in
// the XY plane. The top/bottom bars span the full width (covering the corners);
// the left/right bars fill the sides between them.
void buildFrame(std::vector<vkeng::Vertex>& verts, std::vector<uint32_t>& idx,
                float w, float h, float thickness, float depth) {
    const float t = thickness;
    const float d = depth;
    vkeng::Mesh::appendBox(verts, idx, {0.0f,  h / 2 + t / 2, 0.0f}, {w + 2 * t, t, d});
    vkeng::Mesh::appendBox(verts, idx, {0.0f, -h / 2 - t / 2, 0.0f}, {w + 2 * t, t, d});
    vkeng::Mesh::appendBox(verts, idx, {-w / 2 - t / 2, 0.0f, 0.0f}, {t, h, d});
    vkeng::Mesh::appendBox(verts, idx, { w / 2 + t / 2, 0.0f, 0.0f}, {t, h, d});
}

} // namespace

namespace vkeng {
void buildDemoScene(Engine& engine, const std::string& photoPath) {
    // Ground: checker-textured plane.
    Texture* checker = engine.makeCheckerTexture(16);
    std::vector<Vertex> gv; std::vector<uint32_t> gi;
    Mesh::makePlane(gv, gi, 24.0f, 1);
    Mesh* ground = engine.addMesh(gv, gi, checker);
    ground->setColor(glm::vec4(1.0f));
    ground->setMaterial(8.0f, 0.05f);

    // Cube sitting on the ground.
    std::vector<Vertex> cv; std::vector<uint32_t> ci;
    Mesh::makeCube(cv, ci, 1.6f);
    Mesh* cube = engine.addMesh(cv, ci, engine.defaultTexture());
    cube->setColor(glm::vec4(0.85f, 0.28f, 0.22f, 1.0f));
    cube->setMaterial(48.0f, 0.6f);
    cube->setModel(glm::translate(glm::mat4(1.0f), glm::vec3(-1.9f, 0.8f, 0.0f)));

    // Sphere beside it.
    std::vector<Vertex> sv; std::vector<uint32_t> si;
    Mesh::makeSphere(sv, si, 1.0f, 48, 32);
    Mesh* sphere = engine.addMesh(sv, si, engine.defaultTexture());
    sphere->setColor(glm::vec4(0.22f, 0.55f, 0.92f, 1.0f));
    sphere->setMaterial(64.0f, 0.85f);
    sphere->setModel(glm::translate(glm::mat4(1.0f), glm::vec3(1.9f, 1.0f, 0.4f)));

    // Framed photograph (kept at its native 16:9), standing behind the objects
    // and yawed to face the default camera position.
    TextureParams pp;
    pp.format = vk::Format::eR8G8B8A8Srgb; // hardware sRGB->linear decode
    pp.mipmaps = true;
    pp.addressMode = vk::SamplerAddressMode::eClampToEdge;
    Texture* photo = engine.loadTextureFile(photoPath, pp);
    if (photo) {
        const float W = 3.2f;
        const float H = W * 9.0f / 16.0f; // preserve 16:9 exactly
        const float thickness = 0.16f;
        const float depth = 0.12f;

        glm::mat4 model =
            glm::translate(glm::mat4(1.0f), glm::vec3(-0.8f, 1.05f, -2.6f)) *
            glm::rotate(glm::mat4(1.0f), glm::radians(44.0f), glm::vec3(0.0f, 1.0f, 0.0f));

        // The image itself.
        std::vector<Vertex> qv; std::vector<uint32_t> qi;
        Mesh::makeQuad(qv, qi, W, H);
        Mesh* image = engine.addMesh(qv, qi, photo);
        image->setColor(glm::vec4(1.0f));
        image->setMaterial(4.0f, 0.05f); // matte print, minimal specular wash-out
        image->setModel(model);

        // The frame border (dark wood), sharing the image's transform.
        std::vector<Vertex> fv; std::vector<uint32_t> fi;
        buildFrame(fv, fi, W, H, thickness, depth);
        Mesh* frame = engine.addMesh(fv, fi, engine.defaultTexture());
        frame->setColor(glm::vec4(0.30f, 0.20f, 0.12f, 1.0f));
        frame->setMaterial(16.0f, 0.25f);
        frame->setModel(model);
    } else {
        std::cerr << "[demo] photo not loaded from '" << photoPath
                  << "'; building the scene without the framed picture\n";
    }

    engine.setLight(glm::vec3(0.45f, 0.9f, 0.4f),
                    glm::vec3(1.0f, 0.97f, 0.92f),
                    glm::vec3(0.20f, 0.22f, 0.28f));
    engine.camera().setTarget(glm::vec3(0.0f, 0.6f, 0.0f));
}
} // namespace vkeng