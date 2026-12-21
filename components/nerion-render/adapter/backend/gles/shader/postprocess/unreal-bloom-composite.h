/**
 * @file unreal-bloom-composite.h
 * @brief Native shader for the half-resolution Unreal Bloom resolve.
 */

#ifndef NXR_RENDER_ADAPTER_GLES_UNREAL_BLOOM_COMPOSITE_H
#define NXR_RENDER_ADAPTER_GLES_UNREAL_BLOOM_COMPOSITE_H

namespace XOS::Nerion::Detail {

/**
 * @brief Combine five already blurred images and derive additive coverage.
 */
inline constexpr auto glesUnrealBloomComposite = R"glsl(#version 300 es
precision highp float;
in vec2 texcoord;
uniform highp sampler2D bloomLevels[5];
uniform vec4 gains[5];
out vec4 outputColor;

void main() {
    // Resolve the levels at half resolution before the final linear upsample.
    vec3 halo =
        texture(bloomLevels[0], texcoord).rgb * gains[0].rgb +
        texture(bloomLevels[1], texcoord).rgb * gains[1].rgb +
        texture(bloomLevels[2], texcoord).rgb * gains[2].rgb +
        texture(bloomLevels[3], texcoord).rgb * gains[3].rgb +
        texture(bloomLevels[4], texcoord).rgb * gains[4].rgb;
    outputColor = vec4(halo, max(halo.r, max(halo.g, halo.b)));
}
)glsl";

}  // namespace XOS::Nerion::Detail
#endif
