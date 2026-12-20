#pragma once
#include "Mesh.h"
#include <string_view>

namespace vkeng {
// Small bitmap alphabet, one byte per column, low bit at the top.
struct Hud {
    std::vector<Vertex> vertices;
    float width, height, pixel;
    static constexpr glm::vec3 textColor{.86f, .91f, .98f}, accent{.24f, .86f, .94f},
        dark{.05f, .075f, .125f};
    Hud(int w, int h) : width(w), height(h), pixel(float(std::max(1, std::min(w / 480, h / 320)))) {}
    void rect(float x, float y, float w, float h, glm::vec3 color, float depth = .001f) {
        for (auto delta : {glm::vec2{0, 0}, {w, 0}, {w, h}, {0, h}})
            vertices.push_back({{2 * (x + delta.x) / width - 1, 2 * (y + delta.y) / height - 1, depth},
                                {0, 0, 1},
                                {},
                                color});
    }
    void text(float x, float y, std::string_view s, glm::vec3 color = textColor) {
        constexpr std::string_view alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-+/:[]";
        static constexpr unsigned char font[][5] = {
            {126, 9, 9, 9, 126},   {127, 73, 73, 73, 54}, {62, 65, 65, 65, 34},  {127, 65, 65, 34, 28},
            {127, 73, 73, 73, 65}, {127, 9, 9, 9, 1},     {62, 65, 73, 73, 122}, {127, 8, 8, 8, 127},
            {0, 65, 127, 65, 0},   {32, 64, 65, 63, 1},   {127, 8, 20, 34, 65},  {127, 64, 64, 64, 64},
            {127, 2, 12, 2, 127},  {127, 4, 8, 16, 127},  {62, 65, 65, 65, 62},  {127, 9, 9, 9, 6},
            {62, 65, 81, 33, 94},  {127, 9, 25, 41, 70},  {38, 73, 73, 73, 50},  {1, 1, 127, 1, 1},
            {63, 64, 64, 64, 63},  {31, 32, 64, 32, 31},  {63, 64, 56, 64, 63},  {99, 20, 8, 20, 99},
            {7, 8, 112, 8, 7},     {97, 81, 73, 69, 67},  {62, 81, 73, 69, 62},  {0, 66, 127, 64, 0},
            {98, 81, 73, 73, 70},  {34, 65, 73, 73, 54},  {24, 20, 18, 127, 16}, {39, 69, 69, 69, 57},
            {62, 73, 73, 73, 48},  {1, 113, 9, 5, 3},     {54, 73, 73, 73, 54},  {6, 73, 73, 73, 62},
            {0, 96, 96, 0, 0},     {8, 8, 8, 8, 8},       {8, 8, 62, 8, 8},      {32, 16, 8, 4, 2},
            {0, 54, 54, 0, 0},     {0, 127, 65, 65, 0},   {0, 65, 65, 127, 0}};
        static_assert(std::size(font) == alphabet.size());
        for (char ch : s) {
            auto i = alphabet.find(ch);
            if (i != alphabet.npos)
                for (int col = 0; col < 5; col++)
                    for (int bit = 0; bit < 7; bit++)
                        if (font[i][col] & (1 << bit))
                            rect(x + col * pixel, y + bit * pixel, pixel, pixel, color, 0);
            x += 6 * pixel;
        }
    }
};
} // namespace vkeng
