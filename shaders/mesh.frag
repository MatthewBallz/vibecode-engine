#version 450

// Scene-uniform block (set 0, binding 0) — identical std140 layout in the
// vertex shader and the C++ SceneUBO struct.
layout(set = 0, binding = 0) uniform SceneUBO {
    mat4 view;        // offset 0
    mat4 proj;        // offset 64
    vec4 lightDir;    // offset 128  xyz = direction TOWARD the light
    vec4 lightColor;  // offset 144  xyz = light radiance
    vec4 viewPos;     // offset 160  xyz = camera world position
    vec4 ambient;     // offset 176  xyz = ambient radiance
} scene;

// Object-uniform block (set 1, binding 0).
layout(set = 1, binding = 0) uniform ObjectUBO {
    mat4 model;       // offset 0
    vec4 color;       // offset 64  xyz = linear albedo tint, w = alpha
    vec4 material;    // offset 80  x = shininess, y = specular intensity
} object;

// Combined image sampler (texture + sampler bound together). Color textures are
// uploaded as *_SRGB formats, so `texture()` returns linear-light values that
// the hardware has already decoded from sRGB.
layout(set = 1, binding = 1) uniform sampler2D tex;

layout(location = 0) in vec3 fragPos;
layout(location = 1) in vec3 fragNormal;
layout(location = 2) in vec2 fragTexCoord;

layout(location = 0) out vec4 outColor;

// Exact sRGB transfer function (OETF), the inverse of the hardware sRGB decode.
// Using this instead of a naive pow(1/2.2) keeps the encode matched to the
// decode so colors round-trip correctly.
vec3 linearToSrgb(vec3 c) {
    c = clamp(c, 0.0, 1.0);
    vec3 lo = c * 12.92;
    vec3 hi = 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055;
    return mix(hi, lo, vec3(lessThanEqual(c, vec3(0.0031308))));
}

void main() {
    vec3 N = normalize(fragNormal);
    vec3 L = normalize(scene.lightDir.xyz);
    vec3 V = normalize(scene.viewPos.xyz - fragPos);

    vec4 texColor = texture(tex, fragTexCoord);
    vec3 albedo = object.color.xyz * texColor.xyz; // linear

    // Ambient + Lambertian diffuse + Blinn-Phong specular, all in linear light.
    vec3 ambient = scene.ambient.xyz * albedo;
    float ndotl = max(dot(N, L), 0.0);
    vec3 diffuse = ndotl * scene.lightColor.xyz * albedo;

    vec3 H = normalize(L + V);
    float ndoth = max(dot(N, H), 0.0);
    float spec = pow(ndoth, max(object.material.x, 1.0));
    vec3 specular = object.material.y * spec * scene.lightColor.xyz;

    vec3 rgb = ambient + diffuse + specular;

    // Encode linear -> sRGB for the UNORM color target / display.
    outColor = vec4(linearToSrgb(rgb), object.color.w * texColor.a);
}