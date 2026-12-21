/**
 * @file lut.h
 * @brief Native three-dimensional color lookup for a fullscreen grade.
 */

#ifndef NXR_RENDER_ADAPTER_GLES_LUT_SHADER_H
#define NXR_RENDER_ADAPTER_GLES_LUT_SHADER_H

namespace XOS::Nerion::Detail {

/**
 * @brief Sample color at the LUT's voxel centers and restore premultiplied coverage.
 */
inline constexpr auto glesLutFragment = R"glsl(#version 300 es
precision highp float;
uniform highp sampler2D image;
uniform highp sampler3D lookup;
uniform vec4 minimumIntensity;
uniform vec4 domainSize;
in vec2 texcoord;
out vec4 outputColor;

void main() {
    vec4 inputColor = texture(image, texcoord);
    if (inputColor.a <= 0.0) {
        outputColor = inputColor;
        return;
    }
    vec3 color = inputColor.rgb / inputColor.a;
    vec3 lattice = clamp((color - minimumIntensity.xyz) * domainSize.xyz,
                          vec3(0.0), vec3(1.0));
    // Map endpoints to the centers of the first and last voxels rather than texture borders.
    float pitch = 1.0 / domainSize.w;
    vec3 uvw = lattice * (1.0 - pitch) + 0.5 * pitch;
    vec3 graded = texture(lookup, uvw).rgb;
    outputColor = vec4(mix(color, graded, minimumIntensity.w) * inputColor.a, inputColor.a);
}
)glsl";

}  // namespace XOS::Nerion::Detail
#endif
