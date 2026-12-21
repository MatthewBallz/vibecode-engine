#include "Engine.h"
#include "Glb.h"
#include <stb_image.h>
#include <memory>
#include <cstring>
#include <bit>
#include <iostream>

namespace vkeng {
Mesh *Engine::addMesh(std::span<const Vertex> v, std::span<const uint32_t> i, Texture *tex) {
    if (v.empty() || i.empty() || !tex || vertices.size() + v.size() > INT32_MAX ||
        indices.size() + i.size() > UINT32_MAX)
        throw std::invalid_argument("Invalid geometry");
    if (i.size() % 3 || *std::max_element(i.begin(), i.end()) >= v.size())
        throw std::invalid_argument("Invalid triangle indices");
    auto &m = meshes.emplace_back();
    m.first = uint32_t(indices.size());
    m.count = uint32_t(i.size());
    m.base = int32_t(vertices.size());
    m.batch = batches.size();
    m.parts.push_back({0, m.count, tex});
    m.box = {v.front().pos, v.front().pos};
    for (auto &p : v) {
        m.box.lo = glm::min(m.box.lo, p.pos);
        m.box.hi = glm::max(m.box.hi, p.pos);
    }
    vertices.insert(vertices.end(), v.begin(), v.end());
    indices.insert(indices.end(), i.begin(), i.end());
    return &m;
}
Mesh *Engine::addModel(const Geometry &model) {
    if (textures.size() + model.images.size() > 64)
        throw std::runtime_error("Texture limit reached");
    std::vector<Texture *> maps;
    for (auto &image : model.images)
        maps.push_back(texture(image.width, image.height, image.pixels.data(), true));
    auto *mesh = addMesh(model.vertices, model.indices, defaultTexture());
    mesh->parts.clear();
    for (auto &p : model.parts)
        mesh->parts.push_back({p.first, p.count, p.texture < 0 ? defaultTexture() : maps.at(p.texture)});
    return mesh;
}
Mesh *Engine::instance(const Mesh &mesh) { return &meshes.emplace_back(mesh); }
Texture *Engine::texture(uint32_t w, uint32_t h, const uint8_t *data, bool repeat) {
    if (textures.size() >= 64)
        throw std::runtime_error("Texture limit reached");
    auto &t = textures.emplace_back();
    t.extent = {w, h};
    t.offset = rgba.size();
    rgba.insert(rgba.end(), data, data + size_t(w) * h * 4);
    constexpr VkFormat fmt = VK_FORMAT_R8G8B8A8_SRGB;
    VkFormatProperties props;
    vkGetPhysicalDeviceFormatProperties(vk.physical, fmt, &props);
    constexpr auto blit = VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT |
                          VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
    t.levels = (props.optimalTilingFeatures & blit) == blit ? std::bit_width(std::max(w, h)) : 1;
    vk.image(t.image, t.extent, fmt,
             VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
             VK_SAMPLE_COUNT_1_BIT, t.levels);
    VkSamplerCreateInfo s{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    s.magFilter = s.minFilter = VK_FILTER_LINEAR;
    s.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    s.maxLod = float(t.levels - 1);
    s.addressModeU = s.addressModeV = s.addressModeW =
        repeat ? VK_SAMPLER_ADDRESS_MODE_REPEAT : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VK_CHECK(vkCreateSampler(vk.device, &s, nullptr, &t.sampler));
    t.set = descriptor(1);
    VkDescriptorImageInfo image{t.sampler, t.image.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    write.dstSet = t.set;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo = &image;
    vkUpdateDescriptorSets(vk.device, 1, &write, 0, nullptr);
    return &t;
}
Texture *Engine::loadTextureFile(const std::string &path) {
    int w, h, n;
    std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> data(stbi_load(path.c_str(), &w, &h, &n, 4),
                                                              stbi_image_free);
    if (!data)
        return nullptr;
    return texture(w, h, data.get());
}
Texture *Engine::makeCheckerTexture(uint32_t cells) {
    const auto res = cells * 8;
    std::vector<uint8_t> px(size_t(res) * res * 4, 255);
    for (uint32_t y = 0; y < res; y++)
        for (uint32_t x = 0; x < res; x++) {
            auto *p = &px[(size_t(y) * res + x) * 4];
            bool even = ((x / 8 + y / 8) % 2) == 0;
            p[0] = even ? 229 : 63;
            p[1] = even ? 229 : 76;
            p[2] = even ? 229 : 89;
        }
    return texture(res, res, px.data(), true);
}
static void uploadImage(VkCommandBuffer cmd, VkBuffer src, const Texture &t, VkDeviceSize base) {
    constexpr auto transfer = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
    constexpr auto read = VK_ACCESS_2_TRANSFER_READ_BIT, write = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    constexpr auto srcLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                   dstLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    VkImage image = t.image.handle;
    transition(cmd, image, VK_IMAGE_LAYOUT_UNDEFINED, dstLayout, 0, 0, transfer, write,
               VK_IMAGE_ASPECT_COLOR_BIT, 0, t.levels);
    VkBufferImageCopy copy{};
    copy.bufferOffset = base + t.offset;
    copy.imageExtent = {t.extent.width, t.extent.height, 1};
    copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    vkCmdCopyBufferToImage(cmd, src, image, dstLayout, 1, &copy);
    int w = int(t.extent.width), h = int(t.extent.height);
    for (uint32_t j = 0; j < t.levels; j++) {
        bool next = j + 1 < t.levels;
        if (next) {
            transition(cmd, image, dstLayout, srcLayout, transfer, write, transfer, read,
                       VK_IMAGE_ASPECT_COLOR_BIT, j);
            VkImageBlit blit{};
            blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, j, 0, 1};
            blit.srcOffsets[1] = {w, h, 1};
            w = std::max(w / 2, 1);
            h = std::max(h / 2, 1);
            blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, j + 1, 0, 1};
            blit.dstOffsets[1] = {w, h, 1};
            vkCmdBlitImage(cmd, image, srcLayout, image, dstLayout, 1, &blit, VK_FILTER_LINEAR);
        }
        transition(cmd, image, next ? srcLayout : dstLayout, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                   transfer, next ? read : write, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                   VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, VK_IMAGE_ASPECT_COLOR_BIT, j);
    }
}
// Each upload owns one immutable vertex/index buffer. Existing instances keep their batch.
void Engine::upload() {
    if (vertices.empty())
        throw std::runtime_error("No scene");
    auto &[geometry, indexOffset] = batches.emplace_back();
    indexOffset = vertices.size() * sizeof(Vertex);
    auto bytes = indexOffset + indices.size() * sizeof(uint32_t);
    vk.buffer(geometry, bytes,
              VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT |
                  VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
    vk.buffer(staging, bytes + rgba.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true);
    auto *out = static_cast<uint8_t *>(staging.mapped);
    std::memcpy(out, vertices.data(), indexOffset);
    std::memcpy(out + indexOffset, indices.data(), bytes - indexOffset);
    if (!rgba.empty())
        std::memcpy(out + bytes, rgba.data(), rgba.size());
    auto cmd = vk.command();
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VK_CHECK(vkBeginCommandBuffer(cmd, &begin));
    VkBufferCopy copy{0, 0, bytes};
    vkCmdCopyBuffer(cmd, staging.handle, geometry.handle, 1, &copy);
    for (; uploadedTextures < textures.size(); ++uploadedTextures)
        uploadImage(cmd, staging.handle, textures[uploadedTextures], bytes);
    VkMemoryBarrier2 b{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
    b.srcStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
    b.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    b.dstStageMask = VK_PIPELINE_STAGE_2_VERTEX_INPUT_BIT;
    b.dstAccessMask = VK_ACCESS_2_INDEX_READ_BIT | VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT;
    VkDependencyInfo dep{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    dep.memoryBarrierCount = 1;
    dep.pMemoryBarriers = &b;
    vkCmdPipelineBarrier2(cmd, &dep);
    VK_CHECK(vkEndCommandBuffer(cmd));
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &cmd;
    VK_CHECK(vkQueueSubmit(vk.queue, 1, &submit, VK_NULL_HANDLE));
    VK_CHECK(vkQueueWaitIdle(vk.queue));
    vkFreeCommandBuffers(vk.device, vk.pool, 1, &cmd);
    vk.release(staging);
    std::vector<Vertex>().swap(vertices);
    std::vector<uint32_t>().swap(indices);
    std::vector<uint8_t>().swap(rgba);
}
} // namespace vkeng
