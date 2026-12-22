// Single-pass hero background crossfade — deko3d / uam
//
// Blends two full-screen hero textures in one fragment pass instead of two
// full-screen alpha-blended draws. Halves the destination writes and draw
// calls during a hero transition.
#version 460

layout (location = 0) in vec2 fragUV;
layout (location = 1) in vec4 fragColor;

layout (binding = 0) uniform sampler2D texFrom;
layout (binding = 1) uniform sampler2D texTo;

layout (std140, binding = 1) uniform FsUniforms {
    int   useTexture;
    float mixAmount;
    float param2;
    float param3;
};

layout (location = 0) out vec4 outColor;

void main() {
    vec4 fromColor = texture(texFrom, fragUV);
    vec4 toColor = texture(texTo, fragUV);
    float t = clamp(mixAmount, 0.0, 1.0);
    vec4 c = mix(fromColor, toColor, t) * fragColor;
    if (c.a <= 0.0) discard;
    outColor = c;
}
