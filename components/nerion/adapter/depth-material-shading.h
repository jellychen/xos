/**
 * @file depth-material-shading.h
 * @brief Map-based cutout and depth encoding shared by the forward shaders.
 */

#ifndef NXR_ADAPTER_DEPTH_MATERIAL_SHADING_H
#define NXR_ADAPTER_DEPTH_MATERIAL_SHADING_H

namespace XOS::Nerion::Detail {

/**
 * @brief Evaluate depth coverage and pack normalized depth in the selected channel layout.
 * @details Compose after the fragment texture interface. Metal passes the native resources
 * explicitly. GLSL uses the material map bindings already declared by its forward shader.
 */
inline constexpr auto kDepthMaterialShading = R"shader(
#ifndef NXR_BASE_ALPHA_PARAMETERS
#define NXR_BASE_ALPHA_PARAMETERS
#define NXR_BASE_ALPHA_ARGUMENTS
#endif

/**
 * @brief Check depth coverage before writing any color or depth.
 * @param uv Base map coordinates.
 * @param alphaUv Independent alpha map coordinates.
 * @param maps Packed mask indicating which textures are bound.
 * @param opacity Uniform opacity in basic mode, or one in the packed modes.
 * @param cutoff Minimum accepted coverage. Zero disables the map test.
 * @return True when the sample should be recorded.
 */
bool NxrDepthMaterialCovers(NXR_BASE_ALPHA_PARAMETERS float2 uv, float2 alphaUv,
                            int maps, float opacity, float cutoff) {
    // Maps influence the depth silhouette only when alpha testing is active.
    if (cutoff <= 0.0) {
        return true;
    }
    float coverage = opacity;
    if ((maps & 1) != 0) {
        coverage *= NXR_SAMPLE(baseMap, uv).a;
    }
    if ((maps & 8) != 0) {
        coverage *= NXR_SAMPLE(aoMap, alphaUv).g;
    }
    return coverage >= cutoff;
}

/**
 * @brief Encode projected depth using base-256 digits or inverted grayscale.
 * @param clipZW Perspective-correct clip coordinates in the renderer's zero-to-one convention.
 * @param packing Output layout in DepthPacking order.
 * @param opacity Coverage used only by the grayscale preview.
 * @return Premultiplied grayscale or a channel payload in the packed modes.
 */
float4 NxrDepthMaterialColor(float2 clipZW, int packing, float opacity) {
    float depth = clamp(clipZW.x / clipZW.y, 0.0, 1.0);
    if (packing == 1) {
        /*
         * ESSL 3.00 requires a constant initializer for a local const declaration.
         */
        float value = (1.0 - depth) * opacity;
        return float4(value, value, value, opacity);
    }
    // Keep both endpoints exactly representable without carrying beyond the most significant byte.
    if (depth == 0.0 || depth == 1.0) {
        return float4(depth, depth, packing == 2 ? 0.0 : depth, packing == 4 ? depth : 1.0);
    }
    if (packing == 2) {
        float digits = depth * 256.0;
        return float4(floor(digits) / 255.0, fract(digits), 0.0, 1.0);
    }

    // The final channel retains the fractional digit. Higher channels map an integer byte to UNORM.
    float digits = depth * (packing == 4 ? 16777216.0 : 65536.0);
    float low = fract(digits);
    float shifted = floor(digits) / 256.0;
    float next = fract(shifted) * (256.0 / 255.0);
    if (packing == 3) {
        return float4(floor(shifted) / 255.0, next, low, 1.0);
    }
    shifted = floor(shifted) / 256.0;
    return float4(floor(shifted) / 255.0, fract(shifted) * (256.0 / 255.0), next, low);
}
)shader";

}  // namespace XOS::Nerion::Detail
#endif
