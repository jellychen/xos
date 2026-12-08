/**
 * @file output-shader.h
 * @brief METAL output tone mapping and color space conversion.
 */

#ifndef NXR_ADAPTER_METAL_OUTPUT_SHADER_H
#define NXR_ADAPTER_METAL_OUTPUT_SHADER_H

namespace XOS::Nerion::Detail {

/**
 * @brief Encode final output while keeping alpha coverage linear.
 */
inline constexpr auto metalOutputFragment = R"msl(
float3 NxrAces(float3 sceneColor, float exposure) {
    // Convert linear sRGB into ACES AP1 for the Stephen Hill RRT/ODT fit.
    float3x3 inputMatrix = float3x3(
        float3(0.59719, 0.07600, 0.02840),
        float3(0.35458, 0.90834, 0.13383),
        float3(0.04823, 0.01566, 0.83777));
    float3x3 outputMatrix = float3x3(
        float3(1.60475, -0.10208, -0.00327),
        float3(-0.53108, 1.10813, -0.07276),
        float3(-0.07367, -0.00605, 1.07602));
    float3 color = inputMatrix * (sceneColor * (exposure / 0.6));
    float3 p = color * (color + 0.0245786) - 0.000090537;
    float3 q = color * (0.983729 * color + 0.4329510) + 0.238081;
    return outputMatrix * (p / q);
}

float3 NxrCineon(float3 exposed) {
    // Remove the film's black offset before evaluating the toe and shoulder.
    float3 color = max(exposed - 0.004, float3(0.0));
    float3 slope = 6.2 * color;
    float3 film = color * (slope + 0.5) / (color * (slope + 1.7) + 0.06);
    // Undo the curve's display gamma so the caller can choose the output transfer.
    return pow(film, float3(2.2));
}

float3 NxrAgx(float3 exposed) {
    const float3x3 toRec2020 = float3x3(
        float3(0.6274, 0.0691, 0.0164),
        float3(0.3293, 0.9195, 0.0880),
        float3(0.0433, 0.0113, 0.8956));
    const float3x3 inset = float3x3(
        float3(0.856627153315983, 0.137318972929847, 0.11189821299995),
        float3(0.0951212405381588, 0.761241990602591, 0.0767994186031903),
        float3(0.0482516061458583, 0.101439036467562, 0.811302368396859));
    const float3x3 outset = float3x3(
        float3(1.1271005818144368, -0.1413297634984383, -0.14132976349843826),
        float3(-0.11060664309660323, 1.157823702216272, -0.11060664309660294),
        float3(-0.016493938717834573, -0.016493938717834257, 1.2519364065950405));
    const float3x3 toLinearSrgb = float3x3(
        float3(1.6605, -0.1246, -0.0182),
        float3(-0.5876, 1.1329, -0.1006),
        float3(-0.0728, -0.0083, 1.1187));

    // The reference base look spans 16.5 stops around 18% gray in the log domain.
    const float3x3 toAgx = inset * toRec2020;
    float3 logColor = log2(max(toAgx * exposed, float3(1e-10)));
    float3 x = clamp((logColor + 12.47393) / 16.5, float3(0.0), float3(1.0));
    float3 x2 = x * x;
    float3 x4 = x2 * x2;
    float3 sigmoid = x4 * (15.5 * x2 - 40.14 * x + 31.96)
        + x2 * (0.4298 - 6.868 * x) + 0.1191 * x - 0.00232;
    float3 rec2020 = pow(max(outset * sigmoid, float3(0.0)), float3(2.2));
    return toLinearSrgb * rec2020;
}

float3 NxrNeutral(float3 exposed) {
    // Subtract the black offset equally so diffuse surface color is preserved.
    const float shoulder = 0.76;
    float darkest = min(exposed.r, min(exposed.g, exposed.b));
    float offset = darkest < 0.08 ? darkest * (1.0 - 6.25 * darkest) : 0.04;
    float3 color = exposed - offset;
    float peak = max(color.r, max(color.g, color.b));
    if (peak < shoulder) {
        return color;
    }

    // Compress the peak at constant hue, then desaturate the strongest highlights.
    const float range = 1.0 - shoulder;
    float compressed = 1.0 - range * range / (peak - shoulder + range);
    float chroma = 1.0 / (1.0 + 0.15 * (peak - compressed));
    return mix(float3(compressed), color * (compressed / peak), chroma);
}

float4 NxrOutputColor(float4 premultiplied, float4 parameters) {
    float alpha = clamp(premultiplied.a, 0.0, 1.0);
    if (alpha <= 0.0) return float4(0.0);
    // Tone mapping and transfer functions operate on straight RGB. Keep coverage linear.
    float3 straight = max(premultiplied.rgb / alpha, float3(0.0));
    if (parameters.w > 0.0) {
        // Restore retained display values before entering a linear View composition.
        float3 toe = straight / 12.92;
        float3 shoulder = pow((straight + 0.055) / 1.055, float3(2.4));
        return float4(mix(toe, shoulder, step(float3(0.04045), straight)) * alpha, alpha);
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
    straight = clamp(straight, float3(0.0), float3(1.0));
    if (parameters.z > 0.0) {
        float3 toe = straight * 12.92;
        float3 shoulder = 1.055 * pow(straight, float3(1.0 / 2.4)) - 0.055;
        straight = mix(toe, shoulder, step(float3(0.0031308), straight));
    }
    return float4(straight * alpha, alpha);
}

fragment float4 OutputFragment(Varying in [[stage_in]], constant float4& parameters [[buffer(0)]],
                               texture2d<float> image [[texture(0)]]) {
    constexpr sampler imageSampler(address::clamp_to_edge, filter::nearest);
    return NxrOutputColor(image.sample(imageSampler, in.uv), parameters);
}
)msl";

}  // namespace XOS::Nerion::Detail

#endif
