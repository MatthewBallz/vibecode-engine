#include "Character.h"
#include <glm/gtc/matrix_transform.hpp>
#include <cmath>

namespace vkeng {

namespace {
constexpr float kPi = 3.14159265358979323846f;

// Append a box transformed by `xform` (baked into the target space), matching
// Mesh::appendBox's face/normal/UV convention. Cull mode is None, so winding
// is irrelevant; normals are rotated here and normalized in the shader.
void appendBoxT(std::vector<Vertex>& verts, std::vector<uint32_t>& idx,
                const glm::mat4& xform, glm::vec3 center, glm::vec3 size) {
    const glm::vec3 h = size * 0.5f;
    struct Face { glm::vec3 n, u, v; };
    const Face faces[6] = {
        {{ 0, 0, 1}, { 1, 0, 0}, {0, 1, 0}},
        {{ 0, 0,-1}, {-1, 0, 0}, {0, 1, 0}},
        {{ 1, 0, 0}, { 0, 0,-1}, {0, 1, 0}},
        {{-1, 0, 0}, { 0, 0, 1}, {0, 1, 0}},
        {{ 0, 1, 0}, { 1, 0, 0}, {0, 0,-1}},
        {{ 0,-1, 0}, { 1, 0, 0}, {0, 0, 1}},
    };
    auto extentAlong = [&](glm::vec3 axis) {
        if (std::fabs(axis.x) > 0.5f) return h.x;
        if (std::fabs(axis.y) > 0.5f) return h.y;
        return h.z;
    };
    const glm::mat3 R(xform);
    for (const auto& f : faces) {
        uint32_t base = static_cast<uint32_t>(verts.size());
        glm::vec3 fc = center + f.n * extentAlong(f.n);
        const float eu = extentAlong(f.u);
        const float ev = extentAlong(f.v);
        glm::vec3 p0 = fc - f.u * eu - f.v * ev;
        glm::vec3 p1 = fc + f.u * eu - f.v * ev;
        glm::vec3 p2 = fc + f.u * eu + f.v * ev;
        glm::vec3 p3 = fc - f.u * eu + f.v * ev;
        glm::vec3 n = glm::normalize(R * f.n);
        verts.push_back({glm::vec3(xform * glm::vec4(p0, 1.0f)), n, {0, 0}});
        verts.push_back({glm::vec3(xform * glm::vec4(p1, 1.0f)), n, {1, 0}});
        verts.push_back({glm::vec3(xform * glm::vec4(p2, 1.0f)), n, {1, 1}});
        verts.push_back({glm::vec3(xform * glm::vec4(p3, 1.0f)), n, {0, 1}});
        idx.insert(idx.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
    }
}

struct Props {
    float s;
    float headW, headH, headD, headY;
    float neckW, neckH, neckY;
    float shoulderY, shoulderW, deltW, deltH, deltD, shoulderX;
    float chestW, chestH, chestD, chestY;
    float waistW, waistH, waistD, waistY;
    float hipW, hipH, hipD, hipY;
    float armT, upperLen, foreT, foreLen, handW, handH, handD, armX;
    float thighT, thighLen, calfT, calfLen, footW, footH, footD, legX;
};

Props computeProps(const CharParams& p) {
    Props o{};
    float b = p.build;
    b = b < 0.0f ? 0.0f : (b > 1.0f ? 1.0f : b);
    const float s = p.height / 1.8f;
    o.s = s;
    auto L = [&](float a, float c) { return (a + (c - a) * b) * s; };
    o.headW = L(0.160f, 0.170f); o.headH = 0.240f * s; o.headD = L(0.175f, 0.190f);
    o.headY = p.height - o.headH * 0.5f;
    o.neckW = L(0.085f, 0.135f); o.neckH = 0.070f * s;
    o.neckY = o.headY - o.headH * 0.5f - o.neckH * 0.5f;
    o.shoulderY = p.height * 0.820f; o.shoulderW = L(0.400f, 0.665f);
    o.deltW = L(0.130f, 0.235f); o.deltH = L(0.140f, 0.245f); o.deltD = L(0.150f, 0.240f);
    o.shoulderX = o.shoulderW * 0.5f;
    o.chestW = L(0.330f, 0.585f); o.chestH = 0.300f * s; o.chestD = L(0.195f, 0.295f);
    o.chestY = p.height * 0.710f;
    o.waistW = L(0.250f, 0.360f); o.waistH = 0.240f * s; o.waistD = L(0.170f, 0.220f);
    o.waistY = p.height * 0.550f;
    o.hipW = L(0.270f, 0.370f); o.hipH = 0.160f * s; o.hipD = L(0.170f, 0.220f);
    o.hipY = p.height * 0.500f;
    o.armT = L(0.095f, 0.195f); o.upperLen = 0.300f * s;
    o.foreT = L(0.085f, 0.165f); o.foreLen = 0.270f * s;
    o.handW = L(0.085f, 0.110f); o.handH = 0.110f * s; o.handD = L(0.050f, 0.070f);
    o.armX = o.shoulderW * 0.5f + o.armT * 0.30f;
    o.thighT = L(0.130f, 0.205f); o.thighLen = 0.420f * s;
    o.calfT = L(0.100f, 0.160f); o.calfLen = 0.400f * s;
    o.footW = L(0.100f, 0.130f); o.footH = 0.070f * s; o.footD = 0.200f * s;
    o.legX = o.hipW * 0.27f;
    return o;
}
} // namespace

glm::mat4 charModel(const CharParams& p) {
    return glm::translate(glm::mat4(1.0f), p.pos) *
           glm::rotate(glm::mat4(1.0f), glm::radians(p.yawDeg), glm::vec3(0, 1, 0));
}

void buildCharSkin(const CharParams& p, std::vector<Vertex>& v, std::vector<uint32_t>& i) {
    const Props o = computeProps(p);
    Mesh::appendBox(v, i, {0, o.headY, 0}, {o.headW, o.headH, o.headD});       // head
    Mesh::appendBox(v, i, {0, o.neckY, 0}, {o.neckW, o.neckH, o.neckW});       // neck
    Mesh::appendBox(v, i, {0, o.chestY, 0}, {o.chestW, o.chestH, o.chestD});   // chest
    // Pectoral slabs on the upper-chest front; they grow with `build` so the
    // bulky character reads as muscular while the lean one stays smooth.
    if (p.build > 0.40f) {
        const float t = (p.build - 0.40f) / 0.60f;
        const float pecOut = 0.020f + 0.055f * t;
        for (float sx : {-1.0f, 1.0f})
            Mesh::appendBox(v, i,
                {sx * o.chestW * 0.25f, o.chestY + o.chestH * 0.10f, o.chestD * 0.5f},
                {o.chestW * 0.44f, o.chestH * 0.46f, pecOut});
    }
    Mesh::appendBox(v, i, {0, o.waistY, 0}, {o.waistW, o.waistH, o.waistD});   // waist
    for (float sx : {-1.0f, 1.0f}) {
        Mesh::appendBox(v, i, {sx * o.shoulderX, o.shoulderY, 0},
                        {o.deltW, o.deltH, o.deltD});                          // deltoid
        float uay = o.shoulderY - o.upperLen * 0.5f;
        Mesh::appendBox(v, i, {sx * o.armX, uay, 0}, {o.armT, o.upperLen, o.armT});
        // Biceps bulge on the upper-arm front (grows with build).
        if (p.build > 0.45f) {
            float t = (p.build - 0.45f) / 0.55f;
            Mesh::appendBox(v, i, {sx * o.armX, uay + o.upperLen * 0.08f, o.armT * 0.42f},
                            {o.armT * 0.92f, o.upperLen * 0.55f, o.armT * (0.35f + 0.25f * t)});
        }
        float fay = uay - o.upperLen * 0.5f - o.foreLen * 0.5f;
        Mesh::appendBox(v, i, {sx * o.armX, fay, 0}, {o.foreT, o.foreLen, o.foreT});
        float hy = fay - o.foreLen * 0.5f - o.handH * 0.5f;
        Mesh::appendBox(v, i, {sx * o.armX, hy, 0}, {o.handW, o.handH, o.handD});
    }
    for (float sx : {-1.0f, 1.0f})                                             // feet
        Mesh::appendBox(v, i, {sx * o.legX, o.footH * 0.5f, o.footD * 0.25f},
                        {o.footW, o.footH, o.footD});
}

void buildCharPants(const CharParams& p, std::vector<Vertex>& v, std::vector<uint32_t>& i) {
    const Props o = computeProps(p);
    Mesh::appendBox(v, i, {0, o.hipY, 0}, {o.hipW, o.hipH, o.hipD});           // hips
    const float hipBottom = o.hipY - o.hipH * 0.5f;
    for (float sx : {-1.0f, 1.0f}) {
        float thy = hipBottom - o.thighLen * 0.5f;
        Mesh::appendBox(v, i, {sx * o.legX, thy, 0}, {o.thighT, o.thighLen, o.thighT});
        float kneeY = hipBottom - o.thighLen;
        float cy = kneeY - o.calfLen * 0.5f;
        Mesh::appendBox(v, i, {sx * o.legX, cy, 0}, {o.calfT, o.calfLen, o.calfT});
    }
}

void buildCharFace(const CharParams& p, std::vector<Vertex>& v, std::vector<uint32_t>& i) {
    const Props o = computeProps(p);
    const float eyeY = o.headY + o.headH * 0.05f;
    const float faceZ = o.headD * 0.5f;
    const float eyeW = o.headW * 0.24f, eyeH = o.headH * 0.21f;
    for (float sx : {-1.0f, 1.0f}) // colored iris blocks, slightly proud of the face
        Mesh::appendBox(v, i, {sx * o.headW * 0.24f, eyeY, faceZ},
                        {eyeW, eyeH, o.headD * 0.12f});
}

void buildCharHair(const CharParams& p, std::vector<Vertex>& v, std::vector<uint32_t>& i) {
    const Props o = computeProps(p);
    const float topY = o.headY + o.headH * 0.5f;
    // Brows (hair-colored) above the eyes, on the face front.
    const float browY = o.headY + o.headH * 0.17f;
    for (float sx : {-1.0f, 1.0f})
        Mesh::appendBox(v, i, {sx * o.headW * 0.24f, browY, o.headD * 0.5f},
                        {o.headW * 0.26f, o.headH * 0.07f, o.headD * 0.11f});
    if (p.hairStyle == kHairSpiky) {
        // Voluminous base cap hugging the crown ...
        Mesh::appendBox(v, i, {0, topY - o.headH * 0.08f, 0},
                        {o.headW * 1.18f, o.headH * 0.56f, o.headD * 1.18f});
        // ... then spikes radiating up-and-out around it (varied length/tilt),
        // so it reads as a spiky starburst rather than a uniform crown.
        const int N = 10;
        const float r = o.headW * 0.42f;
        for (int k = 0; k < N; k++) {
            float az = (2.0f * kPi / N) * k + 0.25f;
            float tilt = glm::radians(48.0f + 9.0f * (k % 3));
            float len = o.headH * (0.52f + 0.20f * ((k * 7) % 3) / 2.0f);
            float w = o.headW * 0.24f;
            glm::mat4 x =
                glm::translate(glm::mat4(1.0f),
                               glm::vec3(std::sin(az) * r, topY + o.headH * 0.12f, std::cos(az) * r)) *
                glm::rotate(glm::mat4(1.0f), az, glm::vec3(0, 1, 0)) *
                glm::rotate(glm::mat4(1.0f), tilt, glm::vec3(1, 0, 0));
            appendBoxT(v, i, x, {0, len * 0.5f, 0}, {w, len, w});
        }
        // A few shorter, more upright crown spikes for volume on top.
        for (int k = 0; k < 5; k++) {
            float az = (2.0f * kPi / 5) * k + 0.6f;
            float rr = o.headW * 0.18f;
            float len = o.headH * (0.58f + 0.18f * (k % 2));
            glm::mat4 x =
                glm::translate(glm::mat4(1.0f),
                               glm::vec3(std::sin(az) * rr, topY + o.headH * 0.20f, std::cos(az) * rr)) *
                glm::rotate(glm::mat4(1.0f), az, glm::vec3(0, 1, 0)) *
                glm::rotate(glm::mat4(1.0f), glm::radians(15.0f), glm::vec3(1, 0, 0));
            appendBoxT(v, i, x, {0, len * 0.5f, 0}, {o.headW * 0.22f, len, o.headW * 0.22f});
        }
    } else {
        // Messy: a full rounded mass over the crown, fringe, nape and sides,
        // plus only a few stray tufts (not a uniform ring of spikes).
        Mesh::appendBox(v, i, {0, o.headY + o.headH * 0.20f, 0},
                        {o.headW * 1.14f, o.headH * 0.62f, o.headD * 1.14f});   // crown mass
        Mesh::appendBox(v, i, {0, o.headY + o.headH * 0.26f, o.headD * 0.44f},
                        {o.headW * 1.06f, o.headH * 0.40f, o.headD * 0.26f});   // fringe/bangs
        Mesh::appendBox(v, i, {0, o.headY - o.headH * 0.05f, -o.headD * 0.46f},
                        {o.headW * 1.06f, o.headH * 0.80f, o.headD * 0.26f});   // nape
        for (float sx : {-1.0f, 1.0f})                                          // sides/sideburns
            Mesh::appendBox(v, i, {sx * o.headW * 0.52f, o.headY + o.headH * 0.05f, 0},
                            {o.headW * 0.14f, o.headH * 0.62f, o.headD * 0.90f});
        const float tuftAz[3] = {0.6f, 2.4f, 4.4f};
        const float tuftTilt[3] = {30.0f, 16.0f, 42.0f};
        for (int k = 0; k < 3; k++) {
            float az = tuftAz[k];
            float rr = o.headW * 0.30f;
            float tilt = glm::radians(tuftTilt[k]);
            float len = o.headH * 0.24f;
            glm::mat4 x =
                glm::translate(glm::mat4(1.0f),
                               glm::vec3(std::sin(az) * rr, topY + o.headH * 0.16f, std::cos(az) * rr)) *
                glm::rotate(glm::mat4(1.0f), az, glm::vec3(0, 1, 0)) *
                glm::rotate(glm::mat4(1.0f), tilt, glm::vec3(1, 0, 0));
            appendBoxT(v, i, x, {0, len * 0.5f, 0}, {o.headW * 0.20f, len, o.headD * 0.20f});
        }
    }
}

} // namespace vkeng