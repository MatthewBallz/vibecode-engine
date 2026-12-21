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
    vec4 material;    // offset 80  x = shininess, y = specular intensity, z = illustrated, w = overlay
    vec4 flags;       // offset 96  x = unlit, y = alpha cutoff (0 = disabled)
} object;

// Combined image sampler (texture + sampler bound together). Color textures are
// uploaded as *_SRGB formats, so `texture()` returns linear-light values that
// the hardware has already decoded from sRGB.
layout(set = 1, binding = 1) uniform sampler2D tex;

layout(location = 0) in vec3 fragPos;
layout(location = 1) in vec3 fragNormal;
layout(location = 2) in vec2 fragTexCoord;

layout(location = 3) in vec3 fragTint;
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
    if (object.material.w > 0.5) {
        outColor = vec4(fragTint, 1.0);
        return;
    }
    vec4 texColor = texture(tex, fragTexCoord);
    // glTF alphaMode MASK: cut out fragments below the material's opacity
    // threshold (baseColorFactor alpha * texture alpha).
    if (object.flags.y > 0.0 && texColor.a * object.color.w < object.flags.y) {
        discard;
    }

    vec3 albedo = object.color.xyz * texColor.xyz * fragTint; // linear

    if (object.flags.x > 0.5) {
        // Unlit: output the albedo at full brightness (e.g. the photo companion).
        outColor = vec4(linearToSrgb(albedo), 1.0);
        return;
    }

    vec3 N = normalize(fragNormal);
    vec3 L = normalize(scene.lightDir.xyz);
    vec3 V = normalize(scene.viewPos.xyz - fragPos);

    // Ambient + Lambertian diffuse + Blinn-Phong specular, all in linear light.
    vec3 ambient = scene.ambient.xyz * albedo;
    float ndotl = max(dot(N, L), 0.0);
    vec3 diffuse = ndotl * scene.lightColor.xyz * albedo;

    vec3 H = normalize(L + V);
    float ndoth = max(dot(N, H), 0.0);
    float spec = pow(ndoth, max(object.material.x, 1.0));
    vec3 specular = object.material.y * spec * scene.lightColor.xyz;

    vec3 rgb = ambient + diffuse + specular;

    if (object.material.z > 0.5) {
        // Soft cel transitions, cool bounce, and a narrow grazing highlight.
        float key = dot(N,L);
        vec3 fill = mix(vec3(0.42,0.44,0.57), vec3(0.89,0.87,0.91),
                        smoothstep(-0.15,0.04,key));
        float rim = pow(1.0-clamp(dot(N,V),0.0,1.0), 3.0);
        vec3 edge = mix(vec3(0.12,0.48,0.83),vec3(1.0,0.49,0.15),smoothstep(-0.4,0.4,fragPos.x));
        rgb = albedo * (fill + 0.32*ndotl) + specular * 0.45
            + edge * rim * (0.13+0.38*max(N.y,0.0));
    }

    // Encode linear -> sRGB for the UNORM color target / display.
    outColor = vec4(linearToSrgb(rgb), object.color.w * texColor.a);
}