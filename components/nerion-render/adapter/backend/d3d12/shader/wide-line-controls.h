/**
 * @file wide-line-controls.h
 * @brief Shared native binding and opacity rules for the two D3D12 stroke pipelines.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_SHADER_WIDE_LINE_CONTROLS_H
#define NXR_RENDER_ADAPTER_D3D12_SHADER_WIDE_LINE_CONTROLS_H

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Read the common 128-byte line controls and resolve stroke opacity.
 */
inline constexpr char kWideLineControlsShader[] = R"hlsl(
cbuffer WideLineControls : register(b1) {
    column_major float4x4 lineTransform;
    float4 lineTint;
    float4 lineRaster;
    float4 lineDash;
    float4 strokeProjection;
};

ByteAddressBuffer lineStream : register(t2);

float4 WideLineColor(float4 position, float4 color, float edgeCoverage, float clipCoverage) {
    /*
     * Replacing draws with hardware alpha-to-coverage store straight RGB in
     * surviving samples. Blended draws use premultiplied RGB.
     */
    const bool sampleCoverage = kAlphaToCoverage;
    const uint flags = uint(lineRaster.w);
    const float alpha = edgeCoverage * clipCoverage *
        (((flags & 8u) || sampleCoverage) ? saturate(color.a) : 1.0);
    const bool noFog = (flags & 64u) != 0;
    const float eyeDepth = 1.0 / position.w;
    const float4 source = sampleCoverage ? CoverageColor(color.rgb, alpha, position, eyeDepth, noFog)
        : ApplySceneFog(SceneOutput(float4(color.rgb * alpha, alpha)), position, eyeDepth, noFog);
    return ScaleBlendSource(source);
}
)hlsl";

}  // namespace XOS::Nerion::Detail::D3D
#endif
