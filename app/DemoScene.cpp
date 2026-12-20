#include "DemoScene.h"
#include "Engine.h"
#include "Mesh.h"
#include "Texture.h"
#include "Character.h"
#include <glm/gtc/matrix_transform.hpp>
#include <cstdint>
#include <cmath>
#include <stdexcept>
#include <iostream>
#include <vector>

namespace {

// A rectangular picture frame: four border bars around a WxH image that lies in
// the XY plane. The top/bottom bars span the full width (covering the corners);
// the left/right bars fill the sides between them.
void buildFrame(std::vector<vkeng::Vertex> &verts, std::vector<uint32_t> &idx, float w, float h,
                float thickness, float depth) {
    const float t = thickness;
    const float d = depth;
    vkeng::Mesh::appendBox(verts, idx, {0.0f, h / 2 + t / 2, 0.0f}, {w + 2 * t, t, d});
    vkeng::Mesh::appendBox(verts, idx, {0.0f, -h / 2 - t / 2, 0.0f}, {w + 2 * t, t, d});
    vkeng::Mesh::appendBox(verts, idx, {-w / 2 - t / 2, 0.0f, 0.0f}, {t, h, d});
    vkeng::Mesh::appendBox(verts, idx, {w / 2 + t / 2, 0.0f, 0.0f}, {t, h, d});
}

using namespace vkeng;
using V = glm::vec3;

// Batch the display stands, their inlaid rings and the gallery backdrop.
struct Stage {
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    void box(V center, V size, V color) {
        auto start = vertices.size();
        Mesh::appendBox(vertices, indices, center, size);
        for (auto i = start; i < vertices.size(); ++i)
            vertices[i].tint = color;
    }
    void strip(V a, V b, V c, V d, V normal, V color) {
        auto i = static_cast<uint32_t>(vertices.size());
        for (V p : {a, b, c, d})
            vertices.push_back({p, normal, {}, color});
        indices.insert(indices.end(), {i, i + 1, i + 2, i, i + 2, i + 3});
    }
    // Carry the foot contact shading in the platform's vertex colors.
    void top(float x) {
        const float yaw = glm::radians(x < 0 ? -122.f : -18.f);
        const float scale = x < 0 ? .335f : .35f;
        for (int i = 0; i < 120; ++i) {
            for (int j = 0; j <= 32; ++j) {
                float a = glm::radians(3.f * i);
                V p = V(std::sin(a), 0, std::cos(a)) * (.48f * j / 32);
                float u = (p.x * std::cos(yaw) - p.z * std::sin(yaw)) / scale;
                float v = (p.z * std::cos(yaw) + p.x * std::sin(yaw)) / scale;
                float shade = 1.f;
                for (float s : {-1.f, 1.f}) {
                    float dx = (u - s * (x < 0 ? .525f : .63f)) / .286f;
                    float dz = (v - .088f - s * (x < 0 ? .065f : .21f)) / .53f;
                    shade -= .98f * std::exp(-dx * dx - dz * dz);
                }
                vertices.push_back({V(x, .12f, x < 0 ? .245f : -.245f) + p, V(0, 1, 0), {}, V(.049f, .073f, .124f) * shade});
            }
        }
        auto first = static_cast<uint32_t>(vertices.size()) - 120 * 33;
        for (uint32_t i = 0; i < 120; ++i)
            for (uint32_t j = 0; j < 32; ++j) {
                uint32_t a = first + i * 33 + j, b = first + (i + 1) % 120 * 33 + j;
                indices.insert(indices.end(), {a, b, b + 1, a, b + 1, a + 1});
            }
    }

    // Behind the orbit camera's travel, so the back view stays unobstructed.
    void wall(V blue, V orange) {
        auto paint = [&](float x, float y) {
            float u = std::abs(x) - 1.51f, v = y - 2.04f;
            float glow = std::exp(-.51f * (u * u + v * v));
            return V(.009f, .014f, .031f) +
                   glow * (V(.013f, .018f, .03f) +
                           .10f * glm::mix(blue, orange, glm::smoothstep(-1.1f, 1.1f, x)));
        };
        for (int i = -100; i < 100; ++i)
            for (int j = 0; j < 60; ++j) {
                float x = i * .12f, y = j * .12f;
                float w = i % 5 == 4 ? .106f : .12f;
                auto first = static_cast<uint32_t>(vertices.size());
                for (auto q : {V(x, y, -6), V(x + w, y, -6), V(x + w, y + .12f, -6), V(x, y + .12f, -6)})
                    vertices.push_back({q, V(0, 0, 1), {}, paint(q.x, q.y)});
                indices.insert(indices.end(), {first, first + 1, first + 2, first, first + 2, first + 3});
            }
        box({0, 3, -6.11f}, {24, 9, .16f}, {.005f, .008f, .019f});
        box({0, .165f, -5.95f}, {24, .33f, .08f}, {.014f, .018f, .031f});
        for (float s : {-1.f, 1.f})
            box({s * 6, .345f, -5.95f}, {12, .018f, .1f}, s < 0 ? blue : orange);
    }
    void stand(float x, V accent) {
        top(x);
        V origin(x, 0, x < 0 ? .245f : -.245f);
        const V dark(.013f, .02f, .045f), metal(.062f, .085f, .125f);
        for (int i = 0; i < 120; ++i) {
            float a = glm::radians(3.f * i), b = glm::radians(3.f * (i + 1));
            V p(std::sin(a), 0, std::cos(a)), q(std::sin(b), 0, std::cos(b));
            auto band = [&](float r, float h, float r2, float h2, V col) {
                V bottom = origin + V(0, h, 0), top = origin + V(0, h2, 0);
                strip(bottom + p * r, bottom + q * r, top + q * r2, top + p * r2,
                      glm::normalize((p + q) * (h2 - h) + V(0, 2 * (r - r2), 0)), col);
            };
            band(.515f, 0, .54f, .029f, dark);
            band(.54f, .029f, .54f, .042f, accent);
            band(.54f, .042f, .54f, .101f, dark);
            band(.54f, .101f, .512f, .12f, metal);
            band(.512f, .12f, .489f, .12f, dark);
            band(.489f, .12f, .48f, .12f, accent);
            band(.54f, .029f, .002f, .029f, dark);
            if (i % 3 == 0)
                band(.461f, .1203f, i % 15 == 0 ? .402f : .438f, .1203f, metal);
        }
    }

    void halo(float x, V color) {
        const float factor = 1.84f;
        const V center(x * factor, 2.37f, -5.875f);
        for (int i = 0; i < 180; i++) {
            float a = glm::radians(2.f * i), b = glm::radians(2.f * (i + 1));
            V p(std::cos(a), std::sin(a), 0), q(std::cos(b), std::sin(b), 0);
            auto ring = [&](float r, float w, V c) {
                strip(center + p * (r * factor), center + p * ((r + w) * factor),
                      center + q * ((r + w) * factor), center + q * (r * factor), V(0, 0, 1), c);
            };
            if (i % 60 < 58)
                ring(.706f, .019f, color);
            if (i % 15 < 12)
                ring(.754f, .006f, color * .46f);
            if (i % 60 < 12)
                ring(.771f, .021f, color);
        }
    }
};
} // namespace

namespace vkeng {
void buildDemoScene(Engine &engine, const std::string &photoPath) {
    Stage stage;
    const V blue(.023f, .69f, 1.5f), orange(1.48f, .32f, .025f);
    stage.stand(-.49f, blue);
    stage.stand(.49f, orange);
    stage.halo(-.8f, blue);
    stage.halo(.8f, orange);
    stage.wall(blue, orange);
    // Suspended light strips opposite the reference print.
    for (int k = 0; k < 3; ++k) {
        float x = -2.85f + .25f * k;
        V a(x, 1.5f, -1.32f), b(.143f, 0, 0), c(.316f, .52f, 0);
        stage.strip(a, a + b, a + b + c, a + c, V(0, 0, 1), blue * (1.f - .238f * k));
    }
    // Gallery plinths for the original material samples.
    for (float side : {-1.f, 1.f}) {
        V c = side < 0 ? blue : orange;
        stage.box({side * 1.83f, .21f, -.41f}, {.74f, .42f, .74f}, {.021f, .033f, .06f});
        stage.box({side * 1.83f, .375f, -.41f}, {.746f, .013f, .746f}, c);
        for (int i = 0; i < 3; i++)
            stage.box({side * 1.83f - .08f + .08f * i, .19f, -.032f}, {.042f, .084f, .008f}, c);
    }
    auto *exhibit = engine.addMesh(stage.vertices, stage.indices, engine.defaultTexture());
    if (!exhibit)
        throw std::runtime_error("Cannot create stage mesh");
    exhibit->setMaterial(32.f, .015f);
    auto dir = std::filesystem::path(VKENGINE_ASSET_DIR) / "models";
    if (!std::filesystem::exists(dir))
        dir = "assets/models";
    addCharacter(engine, dir / "cobalt.ply", {-.49f, .121f, .245f}, .335f, -122.f);
    addCharacter(engine, dir / "ember.ply", {.49f, .121f, -.245f}, .35f, -18.f);
    // Ground: checker-textured plane.
    Texture *checker = engine.makeCheckerTexture(16);
    std::vector<Vertex> gv;
    std::vector<uint32_t> gi;
    Mesh::makePlane(gv, gi, 14.0f, 140);
    for (auto &vertex : gv) {
        float x = std::abs(vertex.pos.x), z = vertex.pos.z;
        float center = x - .56f, side = x - 1.83f;
        float ao = 1.f - .94f * std::exp(-2.2f * (center * center + z * z)) -
                   .85f * std::exp(-2.f * (side * side + (z + .41f) * (z + .41f)));
        vertex.tint = V(ao * (.23f + .77f * std::exp(-.11f * z * z)));
    }
    Mesh *ground = engine.addMesh(gv, gi, checker);
    ground->setColor(glm::vec4(.068f, .085f, .128f, 1.f));
    ground->setMaterial(8.0f, 0.004f);

    // The original material samples flank the two characters.
    std::vector<Vertex> cv;
    std::vector<uint32_t> ci;
    Mesh::makeCube(cv, ci, .56f);
    Mesh *cube = engine.addMesh(cv, ci, engine.defaultTexture());
    cube->setColor(glm::vec4(0.85f, 0.28f, 0.22f, 1.0f));
    cube->setMaterial(48.0f, 0.6f);
    cube->setModel(glm::translate(glm::mat4(1.0f), glm::vec3(-1.83f, .70f, -.41f)) *
                   glm::rotate(glm::mat4(1), .29f, V(0, 1, 0)));

    // Sphere beside it.
    std::vector<Vertex> sv;
    std::vector<uint32_t> si;
    Mesh::makeSphere(sv, si, .318f, 48, 32);
    Mesh *sphere = engine.addMesh(sv, si, engine.defaultTexture());
    sphere->setColor(glm::vec4(0.22f, 0.55f, 0.92f, 1.0f));
    sphere->setMaterial(64.0f, 0.85f);
    sphere->setModel(glm::translate(glm::mat4(1.0f), glm::vec3(1.83f, .738f, -.41f)));

    // Preserve the full reference print at its original aspect ratio.
    TextureParams pp;
    pp.format = vk::Format::eR8G8B8A8Srgb; // hardware sRGB->linear decode
    pp.mipmaps = true;
    pp.addressMode = vk::SamplerAddressMode::eClampToEdge;
    Texture *photo = engine.loadTextureFile(photoPath, pp);
    if (photo) {
        const float W = 1.38f;
        const float H = W * 9.0f / 16.0f; // preserve 16:9 exactly
        const float thickness = .045f;
        const float depth = 0.12f;

        glm::mat4 model = glm::translate(glm::mat4(1.0f), glm::vec3(2.414f, 1.735f, -1.32f));

        // The image itself.
        std::vector<Vertex> qv;
        std::vector<uint32_t> qi;
        Mesh::makeQuad(qv, qi, W, H);
        Mesh *image = engine.addMesh(qv, qi, photo);
        image->setColor(glm::vec4(1.0f));
        image->setMaterial(4.0f, 0.05f); // matte print, minimal specular wash-out
        image->setModel(model);

        // The frame border (dark wood), sharing the image's transform.
        std::vector<Vertex> fv;
        std::vector<uint32_t> fi;
        buildFrame(fv, fi, W, H, thickness, depth);
        Mesh *frame = engine.addMesh(fv, fi, engine.defaultTexture());
        frame->setColor(glm::vec4(.31f, .18f, .065f, 1.0f));
        frame->setMaterial(16.0f, 0.25f);
        frame->setModel(model);
    } else {
        std::cerr << "[demo] photo not loaded from '" << photoPath
                  << "'; building the scene without the framed picture\n";
    }

    engine.setLight(V(-.35f, .83f, .63f), V(.93f, .915f, .91f), V(.35f, .38f, .49f));
    engine.camera() = Camera({0, 1.26f, 0}, 4.02f, 90.f, 4.5f, 44.f);
}
} // namespace vkeng
