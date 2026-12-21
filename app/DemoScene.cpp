#include "DemoScene.h"
#include "Engine.h"
#include "Mesh.h"
#include "Texture.h"
#include "Character.h"
#include "GltfLoader.h"
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cstdint>
#include <cmath>
#include <initializer_list>
#include <map>
#include <stdexcept>
#include <iostream>
#include <string>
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

struct Placement {
    V center;
    float scale, yaw, footX, footZ;
};
const Placement cobalt{{-.275f,0,.205f},.335f,-34.f,.525f,.065f};
const Placement ember{{.275f,0,-.205f},.35f,-23.f,.63f,.21f};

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
    void contactShadow(V center, float rx, float rz, float size = .98f) {
        constexpr uint32_t steps = 32;
        for (uint32_t j = 0; j <= steps; ++j) {
            for (uint32_t i = 0; i <= steps; ++i) {
                float x = size * (float(i) / steps - .5f);
                float z = size * (float(j) / steps - .5f);
                float shade = 1.f - .96f * std::exp(-x*x/(rx*rx) - z*z/(rz*rz));
                auto k = static_cast<uint32_t>(vertices.size());
                vertices.push_back({center + V(x,0,z), V(0,1,0), {}, V(.021f,.033f,.06f) * shade});
                if (i && j) {
                    auto a = k - steps - 2;
                    indices.insert(indices.end(), {a, k-1, k, a, k, a+1});
                }
            }
        }
    }

    // Carry the foot contact shading in the platform's vertex colors.
    void top() {
        for (int i = 0; i < 120; ++i) {
            for (int j = 0; j <= 32; ++j) {
                float a = glm::radians(3.f * i);
                V p = V(std::sin(a), 0, std::cos(a)) * (.84f * j / 32);
                float shade = 1.f;
                for (auto actor : {cobalt, ember}) {
                    float yaw = glm::radians(actor.yaw);
                    V local = (p - actor.center) / actor.scale;
                    float u = local.x * std::cos(yaw) - local.z * std::sin(yaw);
                    float v = local.z * std::cos(yaw) + local.x * std::sin(yaw);
                    for (float sign : {-1.f, 1.f}) {
                        float dx = (u - sign * actor.footX) / .286f;
                        float dz = (v - .088f - sign * actor.footZ) / .53f;
                        shade *= 1.f - .98f * std::exp(-dx * dx - dz * dz);
                    }
                }
                vertices.push_back({p + V(0,.12f,0), V(0,1,0), {}, V(.049f,.073f,.124f) * shade});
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
    void stand(V blue, V orange) {
        top();
        V origin(0);
        const V dark(.013f, .02f, .045f), metal(.062f, .085f, .125f);
        for (int i = 0; i < 120; ++i) {
            float a = glm::radians(3.f * i), b = glm::radians(3.f * (i + 1));
            V p(std::sin(a), 0, std::cos(a)), q(std::sin(b), 0, std::cos(b));
            V accent = i < 60 ? orange : blue;
            p *= 1.75f;
            q *= 1.75f;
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
GalleryActors buildDemoScene(Engine &engine, const std::string &photoPath) {
    Stage stage;
    const V blue(.023f, .69f, 1.5f), orange(1.48f, .32f, .025f);
    stage.stand(blue, orange);
    stage.halo(-.8f, blue);
    stage.halo(.8f, orange);
    stage.wall(blue, orange);
    // Suspended light strips opposite the reference print.
    for (int k = 0; k < 3; ++k) {
        float x = -2.85f + .25f * k;
        V a(x, 1.5f, -1.32f), b(.143f, 0, 0), c(.316f, .52f, 0);
        stage.strip(a, a + b, a + b + c, a + c, V(0, 0, 1), blue * (1.f - .238f * k));
    }
    // Plinths for the astronaut and the tennis bird.
    for (float side : {-1.f, 1.f}) {
        V c = side < 0 ? blue : orange;
        stage.box({side * 2.38f, .21f, -.41f}, {.98f, .42f, .98f}, {.021f, .033f, .06f});
        stage.contactShadow({side * 2.38f, .421f, -.41f}, side < 0 ? .25f : .38f,
                            side < 0 ? .25f : .29f);
        stage.box({side * 2.38f, .375f, -.41f}, {.986f, .013f, .986f}, c);
        for (int i = 0; i < 3; i++)
            stage.box({side * 2.38f - .08f + .08f * i, .19f, .084f}, {.042f, .084f, .008f}, c);
    }
    for (float side : {-1.f, 1.f}) {
        V origin(side * 1.14f, 0, .66f);
        stage.box(origin + V(0,.083f,0), {.68f,.166f,.68f}, {.021f,.033f,.06f});
        stage.box(origin + V(0,.126f,0), {.685f,.012f,.685f}, side < 0 ? blue : orange);
        stage.contactShadow(origin + V(0,.167f,0), .25f, .18f, .68f);
    }
    // Pedestals for the large Poly Haven sculptures: the horse on the left and
    // the vintage camera on the right clear the neighbouring plinth exhibits,
    // while the marble bust stands on a slim column in the far right corner.
    struct Pedestal {
        V center;   // x/z position, y = top surface height
        float width, depth;
        V accent;
        float shadowX, shadowZ;
    };
    for (const Pedestal &p : {Pedestal{{-4.10f, 1.04f, -2.50f}, .62f, .64f, blue, .19f, .18f},
                              Pedestal{{4.15f, 1.30f, -2.50f}, 1.10f, 1.10f, orange, .17f, .24f},
                              Pedestal{{5.22f, 1.06f, -4.45f}, .64f, .64f, orange, .17f, .17f}}) {
        const float h = p.center.y;
        stage.box({p.center.x, h * .5f, p.center.z}, {p.width, h, p.depth}, {.021f, .033f, .06f});
        stage.box({p.center.x, h - .045f, p.center.z}, {p.width + .012f, .016f, p.depth + .012f},
                  p.accent);
        stage.contactShadow({p.center.x, h + .001f, p.center.z}, p.shadowX, p.shadowZ,
                            std::max(p.width, p.depth));
    }
    auto *exhibit = engine.addMesh(stage.vertices, stage.indices, engine.defaultTexture());
    if (!exhibit)
        throw std::runtime_error("Cannot create stage mesh");
    exhibit->setMaterial(32.f, .015f);
    auto dir = std::filesystem::path(VKENGINE_ASSET_DIR) / "models";
    if (!std::filesystem::exists(dir))
        dir = "assets/models";
    GalleryActors actors{};
    actors[0] = addCharacter(engine, dir / "cobalt.ply", cobalt.center + V(0,.121f,0), cobalt.scale, cobalt.yaw);
    actors[1] = addCharacter(engine, dir / "ember.ply", ember.center + V(0,.121f,0), ember.scale, ember.yaw);
    // Ground: checker-textured plane.
    Texture *checker = engine.makeCheckerTexture(16);
    std::vector<Vertex> gv;
    std::vector<uint32_t> gi;
    Mesh::makePlane(gv, gi, 14.0f, 140);
    for (auto &vertex : gv) {
        float x = std::abs(vertex.pos.x), z = vertex.pos.z;
        float center = x - .56f, side = x - 2.38f;
        float ao = 1.f - .94f * std::exp(-2.2f * (center * center + z * z)) -
                   .85f * std::exp(-2.f * (side * side + (z + .41f) * (z + .41f)));
        vertex.tint = V(ao * (.23f + .77f * std::exp(-.11f * z * z)));
    }
    Mesh *ground = engine.addMesh(gv, gi, checker);
    ground->setColor(glm::vec4(.068f, .085f, .128f, 1.f));
    ground->setMaterial(8.0f, 0.004f);

    actors[2] = addCharacter(engine, dir / "orbit.ply", {2.38f, .42f, -.41f}, .313f, -10.f);
    actors[3] = addCharacter(engine, dir / "matchpoint.ply", {-2.38f, .42f, -.41f}, .308f, 28.f);
    addCharacter(engine, dir / "AK74M_sm_01.ply", {-2.42f, 2.14f, -1.32f}, 1.25f, 0.f);

    actors[4] = addCharacter(engine, dir / "pip.ply", {-1.14f, .167f, .66f}, .222f, 9.f);
    actors[5] = addCharacter(engine, dir / "relay.ply", {1.14f, .167f, .66f}, .219f, -10.f);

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

        glm::mat4 model = glm::translate(glm::mat4(1.0f), glm::vec3(2.414f, 2.084f, -1.32f));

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

    // ---- Poly Haven sculptures (CC0, see assets/models/polyhaven/CREDITS.md) ----
    // Placement translations are baked so each model's local AABB footprint centre
    // lands on its pedestal/floor spot: world = T * R_y(yaw) * S(scale).
    std::map<std::string, Texture *> modelTextures;
    auto modelTexture = [&](const std::string &path) -> Texture * {
        if (path.empty()) return engine.defaultTexture();
        auto found = modelTextures.find(path);
        if (found != modelTextures.end()) return found->second;
        TextureParams tp;
        tp.format = vk::Format::eR8G8B8A8Srgb;
        tp.mipmaps = true;
        tp.addressMode = vk::SamplerAddressMode::eRepeat;
        Texture *tex = engine.loadTextureFile(path, tp);
        if (!tex) {
            std::cerr << "[demo] model texture not loaded from '" << path
                      << "'; using the default texture\n";
            tex = engine.defaultTexture();
        }
        modelTextures.emplace(path, tex);
        return tex;
    };
    auto placeModel = [&](const char *id, V translation, float yawDeg, float scale) {
        const std::string name = id;
        const auto file = dir / "polyhaven" / name / (name + "_2k.gltf");
        GltfModel model;
        std::string error;
        if (!loadGltf(file.string(), model, &error)) {
            std::cerr << "[demo] model '" << name << "' not loaded from '" << file.string()
                      << "': " << error << "\n";
            return;
        }
        const glm::mat4 placement = glm::translate(glm::mat4(1.0f), translation) *
                                    glm::rotate(glm::mat4(1.0f), glm::radians(yawDeg), V(0, 1, 0)) *
                                    glm::scale(glm::mat4(1.0f), V(scale));
        for (const auto &prim : model.primitives) {
            Mesh *mesh = engine.addMesh(prim.vertices, prim.indices, modelTexture(prim.texturePath));
            if (!mesh) {
                std::cerr << "[demo] model '" << name << "' primitive '" << prim.name
                          << "' could not be uploaded\n";
                continue;
            }
            mesh->setColor(prim.baseColor);
            mesh->setMaterial(prim.shininess, prim.specular);
            if (prim.alphaCutoff > 0.0f)
                mesh->setAlphaMask(prim.alphaCutoff);
            mesh->setModel(placement);
        }
    };
    placeModel("gothic_statue", {-4.5526f, 0.0207f, -4.0450f}, 42.f, 1.30f);
    placeModel("potted_plant_01", {-2.2825f, 0.0154f, -2.3235f}, 25.f, 1.12f);
    placeModel("potted_plant_02", {3.1537f, -0.0001f, -3.6249f}, -25.f, 1.22f);
    placeModel("marble_bust_01", {5.2085f, 1.0599f, -4.4684f}, -36.f, 1.55f);
    placeModel("horse_statue_01", {-4.1070f, 1.0399f, -2.5084f}, 130.f, 3.00f);
    placeModel("Camera_01", {4.3628f, 1.2992f, -2.6039f}, -42.f, 3.10f);

    engine.setLight(V(-.35f, .83f, .63f), V(.93f, .915f, .91f), V(.35f, .38f, .49f));
    engine.camera() = Camera({0, 1.18f, 0}, 4.24f, 90.f, 3.5f, 44.f);
    return actors;
}
} // namespace vkeng
