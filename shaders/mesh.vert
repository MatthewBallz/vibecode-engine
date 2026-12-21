#version 450

// Per-vertex attributes (matches C++ Vertex struct: pos, normal, uv, tint)
layout(location = 0) in vec3 inPos;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec2 inTexCoord;

// Scene-uniform block (set 0, binding 0) — identical layout in mesh.frag
layout(set = 0, binding = 0) uniform SceneUBO {
    mat4 view;        // offset 0
    mat4 proj;        // offset 64
    vec4 lightDir;    // offset 128  xyz = direction TOWARD the light
    vec4 lightColor;  // offset 144  xyz = light radiance
    vec4 viewPos;     // offset 160  xyz = camera world position
    vec4 ambient;     // offset 176  xyz = ambient radiance
} scene;

// Object-uniform block (set 1, binding 0)
layout(set = 1, binding = 0) uniform ObjectUBO {
    mat4 model;       // offset 0
    vec4 color;       // offset 64  xyz = albedo, w = alpha
    vec4 material;    // offset 80  x = shininess, y = specular intensity, z = illustrated shading, w = overlay
    vec4 flags;       // offset 96  x = unlit, y = alpha cutoff (0 = disabled)
} object;

layout(location = 0) out vec3 fragPos;     // world-space position
layout(location = 1) out vec3 fragNormal;  // world-space normal
layout(location = 2) out vec2 fragTexCoord;

layout(location = 3) in vec3 inTint;
layout(location = 3) out vec3 fragTint;

void main() {
    fragTint = inTint;
    if (object.material.w > 0.5) {
        gl_Position = vec4(inPos, 1.0);
        fragPos = inPos;
        fragNormal = inNormal;
        fragTexCoord = inTexCoord;
        return;
    }
    vec4 worldPos = object.model * vec4(inPos, 1.0);
    fragPos = worldPos.xyz;
    // Uniform scale + rotation only in this demo, so mat3(model) preserves
    // normal direction up to normalization.
    fragNormal = mat3(object.model) * inNormal;
    fragTexCoord = inTexCoord;
    gl_Position = scene.proj * scene.view * worldPos;
}