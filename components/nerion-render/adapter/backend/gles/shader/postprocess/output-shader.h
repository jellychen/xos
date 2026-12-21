/**
 * @file output-shader.h
 * @brief GLES output tone mapping and color space conversion.
 */

#ifndef NXR_RENDER_ADAPTER_GLES_OUTPUT_SHADER_H
#define NXR_RENDER_ADAPTER_GLES_OUTPUT_SHADER_H

#include "../aces-shading.h"
#include "../neutral-shading.h"

#include <string>

namespace XOS::Nerion::Detail {

/**
 * @brief Encode final output while keeping alpha coverage linear.
 */
inline const std::string glesOutputFragment = std::string{R"glsl(#version 300 es
precision highp float;
#define float3 vec3
#define float3x3 mat3
)glsl"} + kGlesAcesShading + kGlesNeutralShading +
                                              R"glsl(


vec3 NxrCineon(vec3 exposed) {
    // Remove the film's black offset before evaluating the toe and shoulder.
    vec3 color = max(exposed - 0.004, vec3(0.0));
    vec3 slope = 6.2 * color;
    vec3 film = color * (slope + 0.5) / (color * (slope + 1.7) + 0.06);
    // Undo the curve's display gamma so the caller can choose the output transfer.
    return pow(film, vec3(2.2));
}

vec3 NxrAgx(vec3 exposed) {
    const mat3 toRec2020 = mat3(
        vec3(0.6274, 0.0691, 0.0164),
        vec3(0.3293, 0.9195, 0.0880),
        vec3(0.0433, 0.0113, 0.8956));
    const mat3 inset = mat3(
        vec3(0.856627153315983, 0.137318972929847, 0.11189821299995),
        vec3(0.0951212405381588, 0.761241990602591, 0.0767994186031903),
        vec3(0.0482516061458583, 0.101439036467562, 0.811302368396859));
    const mat3 outset = mat3(
        vec3(1.1271005818144368, -0.1413297634984383, -0.14132976349843826),
        vec3(-0.11060664309660323, 1.157823702216272, -0.11060664309660294),
        vec3(-0.016493938717834573, -0.016493938717834257, 1.2519364065950405));
    const mat3 toLinearSrgb = mat3(
        vec3(1.6605, -0.1246, -0.0182),
        vec3(-0.5876, 1.1329, -0.1006),
        vec3(-0.0728, -0.0083, 1.1187));

    // The reference base look spans 16.5 stops around 18% gray in the log domain.
    const mat3 toAgx = inset * toRec2020;
    vec3 logColor = log2(max(toAgx * exposed, vec3(1e-10)));
    vec3 x = clamp((logColor + 12.47393) / 16.5, vec3(0.0), vec3(1.0));
    vec3 x2 = x * x;
    vec3 x4 = x2 * x2;
    vec3 sigmoid = x4 * (15.5 * x2 - 40.14 * x + 31.96)
        + x2 * (0.4298 - 6.868 * x) + 0.1191 * x - 0.00232;
    vec3 rec2020 = pow(max(outset * sigmoid, vec3(0.0)), vec3(2.2));
    return toLinearSrgb * rec2020;
}

vec4 NxrOutputColor(vec4 premultiplied, vec4 parameters) {
    float alpha = clamp(premultiplied.a, 0.0, 1.0);
    if (alpha <= 0.0) return vec4(0.0);
    // Tone mapping and transfer functions operate on straight RGB. Keep coverage linear.
    vec3 straight = max(premultiplied.rgb / alpha, vec3(0.0));
    if (parameters.w > 0.0) {
        // Restore retained display values before entering a linear View composition.
        vec3 toe = straight / 12.92;
        vec3 shoulder = pow((straight + 0.055) / 1.055, vec3(2.4));
        return vec4(mix(toe, shoulder, step(vec3(0.04045), straight)) * alpha, alpha);
    }
    // A frame-uniform curve ID selects one operator in the existing output pass.
    switch (int(parameters.y)) {
    case 1:
        straight = NxrAces(straight, parameters.x);
        break;
    case 2:
        straight *= parameters.x;
        straight /= 1.0 + straight;
        break;
    case 3:
        straight *= parameters.x;
        break;
    case 4:
        straight = NxrCineon(straight * parameters.x);
        break;
    case 5:
        straight = NxrAgx(straight * parameters.x);
        break;
    case 6:
        straight = NxrNeutral(straight * parameters.x);
        break;
    default:
        break;
    }
    straight = clamp(straight, vec3(0.0), vec3(1.0));
    if (parameters.z > 0.0) {
        vec3 toe = straight * 12.92;
        vec3 shoulder = 1.055 * pow(straight, vec3(1.0 / 2.4)) - 0.055;
        straight = mix(toe, shoulder, step(vec3(0.0031308), straight));
    }
    return vec4(straight * alpha, alpha);
}

in vec2 texcoord;
uniform highp sampler2D image;
uniform vec4 parameters;
out vec4 outputColor;
void main() {
    outputColor = NxrOutputColor(texture(image, texcoord), parameters);
}
)glsl";

}  // namespace XOS::Nerion::Detail

#endif
