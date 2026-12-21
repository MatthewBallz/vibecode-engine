#include "Character.h"
#include "Engine.h"
#include <bit>
#include <charconv>
#include <cmath>
#include <fstream>
#include <glm/gtc/matrix_transform.hpp>
#include <stdexcept>
#include <string_view>

namespace vkeng {
namespace {
// The demo assets use a fixed binary PLY layout. Reject unsupported properties
// instead of consuming mismatched strides, counts or non-triangle faces.
class PaintedPly {
    std::ifstream input;
    std::string line;

    void require(bool ok) {
        if (!ok)
            throw std::runtime_error("Invalid vertex-painted PLY asset");
    }
    void header(std::string_view expected) { require(bool(std::getline(input, line)) && line == expected); }
    uint32_t count(std::string_view prefix, uint32_t limit) {
        require(bool(std::getline(input, line)) && line.starts_with(prefix));
        uint32_t result{};
        auto end = line.data() + line.size();
        auto parsed = std::from_chars(line.data() + prefix.size(), end, result);
        require(parsed.ec == std::errc{} && parsed.ptr == end && result && result <= limit);
        return result;
    }
    uint32_t word() {
        unsigned char bytes[4];
        require(bool(input.read(reinterpret_cast<char *>(bytes), 4)));
        return bytes[0] | (uint32_t(bytes[1]) << 8) | (uint32_t(bytes[2]) << 16) | (uint32_t(bytes[3]) << 24);
    }
    glm::vec3 vector() {
        glm::vec3 v;
        for (int j = 0; j < 3; ++j) {
            v[j] = std::bit_cast<float>(word());
            require(std::isfinite(v[j]));
        }
        return v;
    }

  public:
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    explicit PaintedPly(const std::filesystem::path &path) : input(path, std::ios::binary) {
        if (!input)
            throw std::runtime_error("Cannot open " + path.string());
        header("ply");
        header("format binary_little_endian 1.0");
        auto nv = count("element vertex ", 500000);
        for (auto property : {"x", "y", "z", "nx", "ny", "nz"})
            header(std::string("property float ") + property);
        for (auto channel : {"red", "green", "blue"})
            header(std::string("property uchar ") + channel);
        auto nf = count("element face ", 1000000);
        header("property list uchar uint vertex_indices");
        header("end_header");
        vertices.resize(nv);
        for (auto &vertex : vertices) {
            vertex.pos = vector();
            vertex.normal = vector();
            require(std::abs(glm::length(vertex.normal) - 1.f) < .01f);
            vertex.uv = {};
            for (int j = 0; j < 3; ++j) {
                int byte = input.get();
                require(byte >= 0);
                float c = byte / 255.f;
                vertex.tint[j] = c <= .04045f ? c / 12.92f : std::pow((c + .055f) / 1.055f, 2.4f);
            }
        }
        indices.reserve(nf * 3);
        for (uint32_t i = 0; i < nf; ++i) {
            require(input.get() == 3);
            for (int k = 0; k < 3; ++k) {
                auto index = word();
                require(index < nv);
                indices.push_back(index);
            }
        }
    }
};
} // namespace
Mesh *addCharacter(Engine &engine, const std::filesystem::path &path, glm::vec3 origin, float scale,
                   float yawDegrees) {
    PaintedPly model(path);
    auto *mesh = engine.addMesh(model.vertices, model.indices, engine.defaultTexture());
    if (!mesh)
        throw std::runtime_error("Cannot create character mesh");
    auto transform = glm::translate(glm::mat4(1), origin);
    transform = glm::rotate(transform, glm::radians(yawDegrees), glm::vec3(0, 1, 0));
    mesh->setModel(glm::scale(transform, glm::vec3(scale)));
    mesh->setMaterial(36.f, .046f);
    mesh->setIllustrated();
    return mesh;
}
} // namespace vkeng
