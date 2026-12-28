/**
 * @file matcap.h
 * @brief Apply native D3D12 mesh coverage to Matcap and Inspect shading.
 */

#ifndef NXR_ADAPTER_D3D12_SHADER_MATCAP_H
#define NXR_ADAPTER_D3D12_SHADER_MATCAP_H

#include "inspect-shading.h"
#include "matcap-shading.h"

#include <string>

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Add both view-space color models and native fragment output to the forward vertex source.
 * @param source Shader text containing the surface and raster bindings.
 */
inline void AppendMatcap(std::string& source) {
    source.append(R"hlsl(
#define NXR_MATCAP_PROJECTION_ONLY
#define NXR_MATCAP_TRANSFORM(matrix, value) mul(matrix, value)
#define NxrUnit Unit
)hlsl");
    source.append(kD3D12InspectShading);
    source.append(kD3D12MatcapShading);
    source.append(R"hlsl(
#undef NxrUnit
#undef NXR_MATCAP_PROJECTION_ONLY

float4 ShadeMatcap(LitVarying input, float4 texel, bool front, bool hasBase) {
    const float face = LitFaceSign(front);
    const float3 geometric = LitGeometricNormal(input, face, LitFlatNormal(input));
    const float3 normal = SurfaceNormal(input, geometric, face);

    /*
     * Both models supply color only. Coverage comes from the independently
     * authored base alpha and green opacity image in their own mesh coordinates.
     */
    const bool hasAlpha = opticalMapActive.y != 0;
    const float2 alphaUv = hasAlpha ? MaterialUv(input, 5) : input.uv;
    if (hasAlpha) {
        texel.a *= specularColorMap.Sample(specularColorSampler, alphaUv).g;
    }

    const float4 base = LitBaseColor(input, texel);
    float3 rgb;

    /*
     * The model selector is constant across the draw. Inspect never projects
     * a disk or fetches the baked Matcap texture, even on a mapped surface.
     */
    if (surface.w > 0.0) {
        rgb = NxrInspectColor(base.rgb, input.world, normal, worldToView,
                              eyeDirection.w > 0.0, surface.xyz);
    } else {
        const float2 disk = NxrMatcapDisk(input.world, normal, worldToView);
        /*
         * When small triangles cover only part of a quad under MSAA, derivatives
         * of the final disk coordinates can select a much coarser mip. Project
         * the adjacent positions and normals in the current face's orientation
         * instead. Flat and mapped normals still need the shaded UV derivatives.
         */
        const float2 uv = float2(disk.x, 1.0 - disk.y);
        float2 dx = ddx_fine(uv);
        float2 dy = ddy_fine(uv);
        const float3 worldDx = ddx_fine(input.world);
        const float3 worldDy = ddy_fine(input.world);
        const float3 normalDx = ddx_fine(input.normal);
        const float3 normalDy = ddy_fine(input.normal);
        if (mapActive.y != 0 && mapActive.x == 0 && !LitFlatNormal(input)) {
            dx = (NxrMatcapDisk(input.world + worldDx, (input.normal + normalDx) * face,
                worldToView) - disk) * float2(1, -1);
            dy = (NxrMatcapDisk(input.world + worldDy, (input.normal + normalDy) * face,
                worldToView) - disk) * float2(1, -1);
        }
        const float3 captured = mapActive.y != 0
            ? propertyMap.SampleGrad(propertySampler, uv, dx, dy).rgb
            : (float3)lerp(0.2, 0.8, disk.y);
        rgb = base.rgb * captured;
    }

    const bool noFog = baseUvY.w > 0.0;
    const float clipCoverage = SceneClipCoverage(input.position);
    const float opacity = materialRaster.x;
    const float cutoff = emission.w;
    float coverageAlpha = base.a * opacity * clipCoverage;
    if (kAlphaToCoverage) {
        if (cutoff > 0.0 && (hasBase || hasAlpha)) {
            coverageAlpha = MappedAlphaCoverage(input.uv, alphaUv, input.color.a, texel.a,
                tint.a * opacity, clipCoverage, cutoff, input.position.xy, hasBase,
                hasAlpha, specularColorMap, specularColorSampler);
        } else {
            coverageAlpha = AlphaCoverage(coverageAlpha, cutoff);
        }
    }
#ifdef NXR_ALPHA_HASH
    /*
     * Hash in undeformed mesh coordinates so animation cannot slide the pattern.
     * Explicit cutouts still reject their authored alpha range before output.
     */
    clip(coverageAlpha - AlphaHashThreshold(input.hashPosition));
    if (!kAlphaToCoverage) {
        clip(coverageAlpha - cutoff);
    }
    const float alpha = rasterCoverage.y > 0.0 ? coverageAlpha : 1.0;
    return ScaleBlendSource(ApplySceneFog(
        SceneOutput(float4(rgb * alpha, alpha)), input.position, input.eyeDepth, noFog));
#else
    if (kAlphaToCoverage) {
        clip(coverageAlpha > 0.0 ? 1.0 : -1.0);
        return ScaleBlendSource(CoverageColor(
            rgb, coverageAlpha, input.position, input.eyeDepth, noFog));
    }
    if (cutoff > 0.0) {
        clip(base.a * opacity - cutoff);
    }
    const float alpha = opacity * (materialRaster.w > 0.0 ? saturate(base.a) : 1.0);
    return ScaleBlendSource(ApplySceneFog(
        SceneOutput(float4(rgb * alpha, alpha)), input.position, input.eyeDepth, noFog));
#endif
}

NXR_COLOR_RESULT MatcapFragment(LitVarying input, bool front : SV_IsFrontFace) NXR_COLOR_SEMANTIC {
    return NXR_COLOR_OUT(ShadeMatcap(input, 1.0, front, false));
}

NXR_COLOR_RESULT MatcapMappedFragment(LitVarying input, bool front : SV_IsFrontFace) NXR_COLOR_SEMANTIC {
    return NXR_COLOR_OUT(ShadeMatcap(input, image.Sample(materialSampler, input.uv), front, true));
}
)hlsl");
}

}  // namespace XOS::Nerion::Detail::D3D
#endif
