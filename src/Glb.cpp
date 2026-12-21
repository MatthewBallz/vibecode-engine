#include "Glb.h"
#include <cgltf.h>
#include <stb_image.h>
#include <unordered_map>
#include <glm/gtc/type_ptr.hpp>
#include <memory>
#include <stdexcept>

namespace vkeng {
namespace {
void require(bool ok) {
    if (!ok)
        throw std::runtime_error(
            "Invalid or unsupported GLB (expected embedded static triangles with normals)");
}
glm::vec3 attribute(const cgltf_accessor *a, size_t i) {
    float v[4]{};
    require(!a->is_sparse && cgltf_accessor_read_float(a, i, v, 4));
    require(std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]));
    return {v[0], v[1], v[2]};
}
using ImageMap = std::unordered_map<const cgltf_image *, int>;
int loadImage(Geometry &out, ImageMap &images, const cgltf_image *image) {
    require(image && image->buffer_view && !image->uri);
    if (auto it = images.find(image); it != images.end())
        return it->second;
    require(image->buffer_view->size > 0 && image->buffer_view->size <= 128 * 1024 * 1024);
    auto bytes = cgltf_buffer_view_data(image->buffer_view);
    auto length = int(image->buffer_view->size);
    int w = 0, h = 0, n = 0;
    require(bytes && stbi_info_from_memory(bytes, length, &w, &h, &n) && w > 0 && h > 0 && w <= 8192 &&
            h <= 8192);
    size_t total = size_t(w) * h * 4;
    for (auto &i : out.images)
        total += i.pixels.size();
    require(total <= 256 * 1024 * 1024 && images.size() < 60);
    std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> pixels(
        stbi_load_from_memory(bytes, length, &w, &h, &n, 4), stbi_image_free);
    require(bool(pixels));
    int id = int(out.images.size());
    out.images.push_back({w, h, {pixels.get(), pixels.get() + size_t(w) * h * 4}});
    images.emplace(image, id);
    return id;
}
void append(Geometry &out, const cgltf_primitive &p, glm::mat4 world, ImageMap &images) {
    require(p.type == cgltf_primitive_type_triangles && !p.targets_count && !p.has_draco_mesh_compression);
    auto pos = cgltf_find_accessor(&p, cgltf_attribute_type_position, 0);
    auto normal = cgltf_find_accessor(&p, cgltf_attribute_type_normal, 0);
    auto color = cgltf_find_accessor(&p, cgltf_attribute_type_color, 0);
    require(pos && normal && pos->type == cgltf_type_vec3 && normal->type == cgltf_type_vec3);
    auto first = out.vertices.size();
    size_t count = p.indices ? p.indices->count : pos->count;
    require(count % 3 == 0 && count <= 12000000 - out.indices.size() && pos->count <= 2000000 - first);
    require(!p.indices || !p.indices->is_sparse);
    auto linear = glm::mat3(world);
    auto det = glm::determinant(linear);
    require(std::isfinite(det) && det != 0);
    auto normals = glm::transpose(glm::inverse(linear));
    glm::vec3 base(1);
    if (p.material && p.material->has_pbr_metallic_roughness)
        base = glm::make_vec3(p.material->pbr_metallic_roughness.base_color_factor);
    const cgltf_accessor *uv = nullptr;
    int texture = -1;
    if (p.material && p.material->has_pbr_metallic_roughness) {
        auto &view = p.material->pbr_metallic_roughness.base_color_texture;
        if (view.texture) {
            uv = cgltf_find_accessor(&p, cgltf_attribute_type_texcoord, view.texcoord);
            require(uv && uv->type == cgltf_type_vec2 && !view.has_transform);
            texture = loadImage(out, images, view.texture->image);
        }
    }
    if (!out.parts.empty() && out.parts.back().texture == texture)
        out.parts.back().count += uint32_t(count);
    else
        out.parts.push_back({uint32_t(out.indices.size()), uint32_t(count), texture});
    for (size_t i = 0; i < pos->count; i++) {
        Vertex v{};
        if (uv)
            v.uv = glm::vec2(attribute(uv, i));
        v.pos = world * glm::vec4(attribute(pos, i), 1);
        v.normal = glm::normalize(normals * attribute(normal, i));
        v.tint = color ? base * attribute(color, i) : base;
        require(std::isfinite(glm::length(v.pos)) && std::isfinite(glm::length(v.normal)) &&
                std::isfinite(glm::length(v.tint)));
        out.vertices.push_back(v);
    }
    for (size_t i = 0; i < count; i++) {
        auto index = p.indices ? cgltf_accessor_read_index(p.indices, i) : i;
        require(index < pos->count);
        out.indices.push_back(uint32_t(first + index));
        if (det < 0 && i % 3 == 2)
            std::iter_swap(out.indices.end() - 1, out.indices.end() - 2);
    }
}
} // namespace
Geometry loadGlb(const std::filesystem::path &path) {
    require(std::filesystem::file_size(path) <= 128 * 1024 * 1024);
    cgltf_options opt{};
    cgltf_data *raw = nullptr;
    require(cgltf_parse_file(&opt, path.string().c_str(), &raw) == cgltf_result_success);
    std::unique_ptr<cgltf_data, decltype(&cgltf_free)> data(raw, cgltf_free);
    // Never open sidecar files or resolve URLs from inside a model.
    require(data->file_type == cgltf_file_type_glb && data->buffers_count == 1 && !data->buffers[0].uri &&
            data->bin);
    require(cgltf_load_buffers(&opt, raw, nullptr) == cgltf_result_success &&
            cgltf_validate(raw) == cgltf_result_success);
    require(data->nodes_count <= 8192 && !data->extensions_required_count);
    Geometry out;
    ImageMap images;
    auto scene = data->scene ? data->scene : data->scenes;
    for (size_t i = 0; i < data->nodes_count; i++) {
        auto node = data->nodes + i;
        if (!node->mesh)
            continue;
        auto root = node;
        while (root->parent)
            root = root->parent;
        if (scene && (!scene->nodes_count || std::find(scene->nodes, scene->nodes + scene->nodes_count,
                                                       root) == scene->nodes + scene->nodes_count))
            continue;
        require(!node->skin && !node->has_mesh_gpu_instancing);
        glm::mat4 world;
        cgltf_node_transform_world(node, glm::value_ptr(world));
        for (size_t j = 0; j < node->mesh->primitives_count; j++)
            append(out, node->mesh->primitives[j], world, images);
    }
    require(!out.indices.empty());
    return out;
}
} // namespace vkeng
