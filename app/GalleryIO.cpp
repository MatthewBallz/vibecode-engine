#include "LegacyGallery.h"
#include "DemoScene.h"
#include <sstream>

namespace vkeng {
// Only the legacy file reader knows the historical figure order and paired slots.
bool readGallery(std::istream &in, const World &gallery, World &result) {
    std::string magic;
    int version;
    size_t count;
    if (!(in >> magic >> version >> count) || magic != "VKGALLERY")
        return false;
    in.seekg(0);
    if (version == 3)
        return readScene(in, result);
    const bool four = count == 16 && version == 1;
    if (!four && (count < 18 || count > 2054 || count % 2))
        return false;
    Layout legacy(count);
    if (!readLayout(in, legacy))
        return false;
    World w = gallery;
    constexpr const char *names[] = {"Cobalt", "Ember", "Orbit", "Matchpoint", "Pip", "Relay"};
    size_t figures = four ? 4 : 6;
    for (size_t i = 0; i < count; ++i) {
        auto pose = legacy[i];
        Entity e;
        if (i < figures) {
            if (pose.asset)
                return false;
            for (auto item : w.entities())
                if (w.model(item).key == names[i])
                    e = item;
            if (!e)
                return false;
            if (four && (i == 2 || i == 3) &&
                glm::distance(pose.position, glm::vec3(i == 2 ? 1.83f : -1.83f, .42f, -.41f)) < .0001f)
                pose.position = w.local(e).position;
            w.info(e).visible = w.info(e).active = pose.visible;
        } else if (!pose.visible)
            continue;
        else if (pose.asset)
            e = w.create("Imported model", {"import", pose.asset}, Body::Static);
        else if ((i - figures) % 2)
            e = w.create("Sphere", {"sphere"}, Body::Bouncy);
        else
            e = w.create("Box", {"box"}, Body::Dynamic);
        if (!w.setLocal(e, {pose.position, glm::angleAxis(glm::radians(pose.yaw), glm::vec3(0, 1, 0)),
                            glm::vec3(pose.scale)}))
            return false;
    }
    w.renewHandles();
    result = std::move(w);
    return true;
}
} // namespace vkeng
