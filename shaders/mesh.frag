#version 450

layout(set = 0, binding = 0) uniform SceneUBO {
    mat4 view;
    mat4 proj;
    vec4 lightDir;
    vec4 lightColor;
    vec4 viewPos;
    vec4 ambient;
} scene;

layout(set = 1, binding = 0) uniform ObjectUBO {
    mat4 model;
    vec4 color;
    vec4 material;
} object;

// Combined image sampler (texture + sampler bound together)
layout(set = 1, binding = 1) uniform sampler2D tex;

layout(location = 0) in vec3 fragPos;
layout(location = 1) in vec3 fragNormal;
layout(location = 2) in vec2 fragTexCoord;

layout(location = 0) out vec4 outColor;

void main() {
    vec3 N = normalize(fragNormal);
    vec3 L = normalize(scene.lightDir.xyz);
    vec3 V = normalize(scene.viewPos.xyz - fragPos);

    vec4 texColor = texture(tex, fragTexCoord);
    vec3 albedo = object.color.xyz * texColor.xyz;

    // Ambient
    vec3 ambient = scene.ambient.xyz * albedo;

    // Diffuse (Lambert)
    float ndotl = max(dot(N, L), 0.0);
    vec3 diffuse = ndotl * scene.lightColor.xyz * albedo;

    // Specular (Blinn-Phong)
    vec3 H = normalize(L + V);
    float ndoth = max(dot(N, H), 0.0);
    float spec = pow(ndoth, max(object.material.x, 1.0));
    vec3 specular = object.material.y * spec * scene.lightColor.xyz;

    vec3 rgb = ambient + diffuse + specular;
    // Simple gamma so linear-space lighting reads correctly on an sRGB display.
    rgb = pow(clamp(rgb, 0.0, 1.0), vec3(1.0 / 2.2));

    outColor = vec4(rgb, object.color.w * texColor.a);
}