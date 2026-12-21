#include "LegacyGallery.h"
#include "World.h"
#include <sstream>
#include <stdexcept>
using namespace vkeng;
void check(bool value) {
    if (!value)
        throw std::runtime_error("World check failed");
}
int main() {
    Camera c({0, 0, 0}, 4, 90, 0);
    auto eye = c.eyePosition();
    check(glm::length(c.ray(0, 0, 1.7f) - c.forward()) < .001f);
    check(c.ray(1, -1, 1.7f).x > 0 && c.ray(1, -1, 1.7f).y > 0);
    c.look(30, 12);
    check(glm::length(c.eyePosition() - eye) < .001f && c.forward().x > 0 && c.forward().y < 0);
    Layout a = {{{-1.83f, .42f, -.41f}, 28, .308f, true}, {{0, 1, 2}, 1, .5f, false}};
    std::stringstream s;
    writeLayout(s, a);
    Layout b(2);
    check(readLayout(s, b) && a == b);
    for (auto bad :
         {"VKGALLERY 1 1", "VKGALLERY 1 2 0 0 0 0 -1 1", "VKGALLERY 1 2 0 0 0 0 1 1 0 0 0 0 1 0 junk"}) {
        std::istringstream input(bad);
        check(!readLayout(input, b) && b == a);
    }
    a[1].asset = UINT64_MAX;
    std::stringstream saved;
    writeLayout(saved, a);
    check(readLayout(saved, b) && b == a);
    for (auto invalid : {"VKGALLERY 2 2 0 0 0 0 1 1", "VKGALLERY 3 2", "VKGALLERY 2 2 0 0 0 0 1 1 bad"}) {
        std::istringstream input(invalid);
        check(!readLayout(input, b) && b == a);
    }
    Bounds box{{-1, 0, -1}, {1, 1, 1}};
    check(box.hit({0, .5f, 4}, {0, 0, -1}) == 3 && box.hit({2, 0, 4}, {0, 0, -1}) < 0);
    check(sweepAxis(box, 2, 10, {{{-2, 0, 3}, {2, 2, 3.01f}}}) < 2);
    Player player;
    for (int i = 0; i < 120; i++)
        player.tick({0, 0, -5}, false, {box});
    check(player.feet.z > 1.18f && player.feet.z < 1.2f);
    player.tick({}, true, {box});
    float v = player.vy;
    player.tick({}, true, {box});
    check(player.vy < v);
    for (int i = 0; i < 120; i++)
        player.tick({}, false, {box});
    check(player.grounded && player.feet.y == 0);
    player.feet = {0, 3, 0};
    for (int i = 0; i < 120; i++)
        player.tick({}, false, {box});
    check(player.grounded && std::abs(player.feet.y - 1) < .001f);
}
