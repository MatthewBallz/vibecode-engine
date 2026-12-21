#include "Import.h"
#include <iostream>
#include <fstream>
#include <stdexcept>

int main(int argc, char **argv) try {
    if (argc != 2)
        return 2;
    auto model = vkeng::importFile(argv[1]);
    const auto &geo = model.geometry;
    if (geo.indices.size() != 36 || geo.parts.empty())
        throw std::runtime_error("Expected Blender's default cube");
    auto mesh = vkeng::readSnapshot(model.id);
    if (mesh.indices != geo.indices || mesh.vertices.size() != geo.vertices.size())
        throw std::runtime_error("GLB snapshot mismatch");
    std::ofstream("invalid.glb") << "This is not a GLB";
    try {
        vkeng::importFile("invalid.glb");
    } catch (const std::runtime_error &) {
        return vkeng::readSnapshot(model.id).indices == geo.indices ? 0 : 1;
    }
    throw std::runtime_error("Invalid model was accepted");
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
