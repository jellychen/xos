/**
 * @file shaders.h
 * @brief Assembles Metal shaders for meshes, instanced rectangles, and composition.
 */

#ifndef NXR_RENDER_ADAPTER_METAL_SHADERS_H
#define NXR_RENDER_ADAPTER_METAL_SHADERS_H

#include "aces-shading.h"
#include "fog-shading.h"
#include "neutral-shading.h"
#include "postprocess/horizon-occlusion-shading.h"
#include "postprocess/indirect-history-shading.h"
#include "postprocess/post-noise-shading.h"
#include "postprocess/reflection-history-shading.h"
#include "postprocess/rough-reflection-sampling.h"
#include "postprocess/world-reflection-shading.h"
#include "scene-raster-shading.h"
#include "wide-line-cap-shading.h"
#include "mesh-vertex-msl.h"
#include "mesh-varying-msl.h"
#include "mesh-instances.h"
#include "canvas-instance-msl.h"
#include "canvas-varying-msl.h"
#include "lit-shaders.h"
#include "../../../scene-raster-uniforms.h"
#include "deformation-shader.h"
#include "postprocess/fxaa.h"
#include "postprocess/color-effects.h"
#include "postprocess/halftone.h"
#include "postprocess/transition.h"
#include "postprocess/render-pixelated.h"
#include "postprocess/outline.h"
#include "points.h"
#include "volume.h"
#include "gaussian.h"
#include "wide-line.h"
#include "postprocess/bokeh.h"
#include "postprocess/occlusion.h"
#include "postprocess/lut.h"
#include "postprocess/smaa-weights.h"
#include "postprocess/unreal-bloom-composite.h"
#include "postprocess/output-shader.h"
#include "postprocess/depth-preview.h"
#include "postprocess/screen-space-reflections.h"
#include "postprocess/emissive-light-shader.h"
#include "postprocess/screen-space-indirect-light.h"
#include "postprocess/indirect-history.h"
#include "postprocess/screen-space-ambient-occlusion.h"

#include <string>
#include <optional>

namespace XOS::Nerion::Detail {

/**
 * @brief Functions shared by the Metal mesh, instanced canvas, and composition pipelines.
 */
inline constexpr auto metalShaderFunctions = R"msl(
inline Varying NxrRigidMesh(uint index, device const Vertex* vertices,
                           constant float4x4& transform, device const packed_float2* secondary,
                           device const packed_float4* colors, constant float4* baseUv, float4 tint) {
    const Vertex v = vertices[index];
    float4 uv01, uv23;
    NxrVertexUvs(index, float2(v.uv), secondary, baseUv[1].w, uv01, uv23);
    return {transform * float4(float3(v.position), 1.0),
            NxrTextureUv(uv01, uv23, baseUv[0], baseUv[1]),
            NxrVertexColor(index, colors, baseUv[1].w) * tint, float3(v.position)};
}

vertex Varying MeshVertex(uint index [[vertex_id]], device const Vertex* vertices [[buffer(0)]],
                         constant float4x4& transform [[buffer(1)]],
                         device const packed_float2* secondary [[buffer(11)]],
                         device const packed_float4* colors [[buffer(12)]],
                         constant float4* baseUv [[buffer(13)]]) {
    return NxrRigidMesh(index, vertices, transform, secondary, colors, baseUv, float4(1.0));
}

vertex Varying InstancedMeshVertex(uint index [[vertex_id]], uint instance [[instance_id]],
                         device const Vertex* vertices [[buffer(0)]],
                         constant uint4* entries [[buffer(9)]],
                         device const float4* deltas [[buffer(10)]],
                         device const packed_float2* secondary [[buffer(11)]],
                         device const packed_float4* colors [[buffer(12)]],
                         constant float4* baseUv [[buffer(13)]],
                         device const float4* instances [[buffer(14)]],
                         constant float4* instanceStream [[buffer(15)]]) {
    const Vertex v = vertices[index];
    const NxrRasterInstance placement = NxrLoadInstance(instances, instanceStream, instance);
    float3 position = float3(v.position);
    float3 normal(0.0), tangent(0.0);
    float4 color = NxrVertexColor(index, colors, baseUv[1].w);
    uint2 morph = as_type<uint2>(placement.normal[3].xy);
    if (morph.y != 0) {
        NxrApplyMorph(index, morph.y, entries + morph.x, deltas, position, normal, tangent, color);
    }
    float4 uv01, uv23;
    NxrVertexUvs(index, float2(v.uv), secondary, baseUv[1].w, uv01, uv23);
    return {NxrInstanceClip(placement.transform, instanceStream[0].xy) * float4(position, 1.0),
            NxrTextureUv(uv01, uv23, baseUv[0], baseUv[1]),
            color * placement.tint, float3(v.position)};
}

vertex Varying DeformedMeshVertex(uint index [[vertex_id]], device const Vertex* vertices [[buffer(0)]],
                         constant float4x4& transform [[buffer(1)]],
                         device const SkinVertex* influences [[buffer(5)]],
                         constant float4x4* palette [[buffer(6)]],
                         constant uint& skinned [[buffer(7)]],
                         constant uint& morphCount [[buffer(8)]],
                         constant uint4* entries [[buffer(9)]],
                         device const float4* deltas [[buffer(10)]],
                         device const packed_float2* secondary [[buffer(11)]],
                         device const packed_float4* colors [[buffer(12)]],
                         constant float4* baseUv [[buffer(13)]]) {
    const Vertex v = vertices[index];
    float3 position = float3(v.position);
    float3 normal(0.0), tangent(0.0);
    float4 color = NxrVertexColor(index, colors, baseUv[1].w);
    NxrApplyMorph(index, morphCount, entries, deltas, position, normal, tangent, color);
    const float4 local(position, 1.0);
    float4 uv01, uv23;
    NxrVertexUvs(index, float2(v.uv), secondary, baseUv[1].w, uv01, uv23);
    return {transform * (skinned != 0 ? NxrSkinMatrix(influences[index], palette) * local : local),
            NxrTextureUv(uv01, uv23, baseUv[0], baseUv[1]),
            color, float3(v.position)};
}

float4 NxrUnlitSample(float4 texel, float4 tint, float alphaThreshold) {
    // Apply the coverage rule before fading so all forward outputs agree on the depth mask.
    if (texel.a < alphaThreshold) {
        discard_fragment();
    }
    float alpha = tint.a * (alphaThreshold < -1.0 ? texel.a : 1.0);
    return float4(texel.rgb * tint.rgb, alpha);
}

float4 NxrMeshColor(Varying in, constant float4* material, constant NxrSceneRaster& sceneRaster,
                    constant NxrRasterMaterial& rasterMaterial, texture2d<float> image,
                    sampler imageSampler) {
    bool alphaToCoverage = rasterMaterial.coverage.x > 0.0;
    float clipCoverage = NxrCameraCoverage(in.position, sceneRaster.clipping,
                                           rasterMaterial.clipping, alphaToCoverage);
    if (clipCoverage == 0.0) {
        discard_fragment();
    }
    float4 projective = material[2];
    if (projective.x > 0.0) {
        // Capture images and raster coordinates have the same top-down vertical convention.
        float2 source = in.position.xy * projective.xy - projective.zw;
        constexpr sampler mirrorSampler(address::clamp_to_edge, filter::linear);
        float3 base = image.sample(mirrorSampler, float2(1.0 - source.x, source.y)).rgb;
        float4 tint = material[0];
        float3 reflected = mix(2.0 * base * tint.rgb, 1.0 - 2.0 * (1.0 - base) * (1.0 - tint.rgb),
            step(float3(0.5), base));
        return float4(reflected * tint.a, tint.a);
    }
    float4 texel = image.sample(imageSampler, in.uv) * in.vertexColor;
    const float visibility = NxrFogVisibility(in.position, sceneRaster.fog, material[1].y > 0.0);
    if (rasterMaterial.coverage.z > 0.0) {
        float threshold = material[1].x;
        float alpha = material[0].a * texel.a * clipCoverage;
        if (alphaToCoverage) {
            alpha = NxrAlphaCoverage(alpha, threshold);
        }
        float hash = NxrAlphaHashThreshold(in.hashPosition);
        if (alpha < hash || (!alphaToCoverage && alpha < threshold)) {
            discard_fragment();
        }
        bool blend = rasterMaterial.coverage.y > 0.0;
        return NxrCoverageColor(float4(texel.rgb * material[0].rgb, blend ? alpha : 1.0),
                                sceneRaster.fog, visibility, blend);
    }
    if (alphaToCoverage) {
        float threshold = material[1].x;
        float coverage = material[0].a * clipCoverage * (threshold == -1.0 ? 1.0 : texel.a);
        float alpha = NxrAlphaCoverage(coverage, threshold);
        if (alpha == 0.0) {
            discard_fragment();
        }
        return NxrCoverageColor(float4(texel.rgb * material[0].rgb, alpha), sceneRaster.fog,
                                visibility, rasterMaterial.coverage.y > 0.0);
    }
    return NxrUnlitFogged(NxrUnlitSample(texel, material[0], material[1].x), sceneRaster.fog, visibility);
}

fragment float4 MeshFragment(Varying in [[stage_in]], constant float4* material [[buffer(0)]],
                             texture2d<float> image [[texture(0)]],
                             sampler imageSampler [[sampler(0)]],
                             constant NxrSceneRaster& sceneRaster [[buffer(4)]],
    constant NxrRasterMaterial& rasterMaterial [[buffer(5)]]) {
    return NxrMeshColor(in, material, sceneRaster, rasterMaterial, image, imageSampler);
}

// Depth uses nearest sampling, while color uses the same linear filtering as a regular mirror.
fragment float4 DepthMirrorFragment(Varying in [[stage_in]],
                             constant float4* material [[buffer(0)]],
                             constant NxrSceneRaster& sceneRaster [[buffer(4)]],
    constant NxrRasterMaterial& rasterMaterial [[buffer(5)]],
                             texture2d<float> image [[texture(0)]],
                             depth2d<float> reflectedDepth [[texture(1)]]) {
    float4 projective = material[2];
    float2 source = in.position.xy * projective.xy - projective.zw;
    float2 uv = float2(1.0 - source.x, source.y);
    constexpr sampler nearest(address::clamp_to_edge, filter::nearest);
    float depth = reflectedDepth.sample(nearest, uv);
    float4 clip = float4(2.0 * uv.x - 1.0, 1.0 - 2.0 * uv.y, depth, 1.0);
    if (depth >= 1.0) {
        // Keep the background at the source far plane rather than the oblique far boundary.
        if (material[5].z <= 0.0 || abs(material[4].z) < 1e-8) discard_fragment();
        clip.z = (material[5].z - dot(material[4].xyw, clip.xyw)) / material[4].z;
    }
    float divisor = dot(material[4], clip);
    if (divisor <= 0.0) discard_fragment();
    float height = max(0.0, dot(material[3], clip) / divisor);
    float range = abs(material[5].x);
    if (height > range) discard_fragment();
    float fade = material[5].x > 0.0 ? 1.0 - height / range : 1.0;
    constexpr sampler linear(address::clamp_to_edge, filter::linear);
    return NxrMeshColor(in, material, sceneRaster, rasterMaterial, image, linear) * (material[5].y * fade * fade);
}

fragment ScreenSurfaceOutput1 ScreenMeshFragment1(Varying in [[stage_in]],
                             constant float4* material [[buffer(0)]],
                             texture2d<float> image [[texture(0)]],
                             sampler imageSampler [[sampler(0)]],
                             constant NxrSceneRaster& sceneRaster [[buffer(4)]],
    constant NxrRasterMaterial& rasterMaterial [[buffer(5)]]) {
    const float4 color = NxrMeshColor(in, material, sceneRaster, rasterMaterial, image, imageSampler);
    return {color, float4(0.0, 0.0, 0.0, 1.0), float4(0.0)};
}

fragment ScreenSurfaceOutput2 ScreenMeshFragment2(Varying in [[stage_in]],
                             constant float4* material [[buffer(0)]],
                             texture2d<float> image [[texture(0)]],
                             sampler imageSampler [[sampler(0)]],
                             constant NxrSceneRaster& sceneRaster [[buffer(4)]],
    constant NxrRasterMaterial& rasterMaterial [[buffer(5)]]) {
    const float4 color = NxrMeshColor(in, material, sceneRaster, rasterMaterial, image, imageSampler);
    return {color, float4(0.0, 0.0, 0.0, 1.0),
            float4(0.0), float4(0.0)};
}

fragment ScreenSurfaceOutput3 ScreenMeshFragment3(Varying in [[stage_in]],
                             constant float4* material [[buffer(0)]],
                             texture2d<float> image [[texture(0)]],
                             sampler imageSampler [[sampler(0)]],
                             constant NxrSceneRaster& sceneRaster [[buffer(4)]],
    constant NxrRasterMaterial& rasterMaterial [[buffer(5)]]) {
    const float4 color = NxrMeshColor(in, material, sceneRaster, rasterMaterial, image, imageSampler);
    return {color, float4(0.0, 0.0, 0.0, 1.0),
            float4(0.0), float4(0.0), float4(0.0)};
}

vertex CanvasVarying CanvasVertex(uint vertexIndex [[vertex_id]], uint instanceIndex [[instance_id]],
                                  device const CanvasInstance* instances [[buffer(0)]]) {
    const float2 corner = float2(vertexIndex & 1, vertexIndex >> 1);
    const CanvasInstance instance = instances[instanceIndex];
    return {float4(instance.bounds.xy + corner * instance.bounds.zw, 0.0, 1.0), instance.color};
}

fragment float4 CanvasFragment(CanvasVarying in [[stage_in]]) {
    return float4(in.color.rgb * in.color.a, in.color.a);
}

vertex Varying CompositeVertex(uint index [[vertex_id]]) {
    const float2 uv = float2((index << 1) & 2, index & 2);
    return {float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0), uv, float4(1.0)};
}

/*
 * Average the four encoded samples before quantizing to a byte attachment.
 * Each texel is sampled at its own integer location without filtering.
 */
fragment float4 CanvasResolveFragment(Varying in [[stage_in]], texture2d_ms<float> image [[texture(0)]]) {
    const uint2 pixel = uint2(in.position.xy);
    return 0.25 * (image.read(pixel, 0) + image.read(pixel, 1)
                 + image.read(pixel, 2) + image.read(pixel, 3));
}

fragment float4 CompositeFragment(Varying in [[stage_in]], constant float4& filters [[buffer(0)]],
                                  texture2d<float> image [[texture(0)]]) {
    // Retained View images can differ from the rounded destination extent by a pixel.
    // Resample their premultiplied edges the same way as the other backends.
    constexpr sampler imageSampler(address::clamp_to_edge, filter::linear);
    float4 color;
    float2 offset = filters.zw;
    /*
     * Eevee Film uses a Gaussian fit of the Blackman-Harris reconstruction
     * filter. A radius of 1.5 pixels limits the gather to a 3 by 3 footprint.
     * Keep the ordinary composite on its single filtered texture lookup.
     */
    if (dot(offset, offset) > 0.0) {
        int2 extent = int2(image.get_width(), image.get_height());
        int2 center = int2(in.uv * float2(extent));
        float weightSum = 0.0;
        color = float4(0.0, 0.0, 0.0, 0.0);
        for (int y = -1; y <= 1; ++y) {
            for (int x = -1; x <= 1; ++x) {
                float2 delta = float2(float(x), float(y)) + offset;
                float distance2 = dot(delta, delta);
                if (distance2 < 2.25) {
                    int2 pixel = clamp(center + int2(x, y), int2(0, 0), extent - int2(1, 1));
                    float4 tap = image.read(uint2(pixel));
                    /*
                     * Use YCoCg luminance to bound the influence of an isolated
                     * HDR highlight before it enters the linear accumulation.
                     */
                    float light = max(0.0, dot(tap.rgb, float3(0.25, 0.5, 0.25)));
                    float weight = exp(-0.5 * distance2 / (2.25 * 0.284 * 0.284)) / (4.0 + light);
                    color += tap * weight;
                    weightSum += weight;
                }
            }
        }
        color /= weightSum;
    } else {
        color = image.sample(imageSampler, in.uv);
    }
    float luma = dot(color.rgb, float3(0.2126, 0.7152, 0.0722));
    color.rgb = mix(color.rgb, float3(luma), filters.x);
    return color * filters.y;
}
)msl";

/**
 * @brief Assemble the type declarations ahead of the shader entry points.
 * @param response Optional material layout to specialize for the lit fragment.
 * @param interpret Share a register interpreter across heterogeneous programs.
 * @param layered Evaluate independent SVM closures in a single forward draw.
 * @param screenOutputs Material attachment mask, empty for the complete device library.
 * @return Complete source for one Metal library.
 */
inline std::string MetalShaderSource(
    const ViewResponse*     response      = nullptr,
    bool                    interpret     = false,
    bool                    layered       = false,
    std::optional<unsigned> screenOutputs = std::nullopt) {
    std::string source = "#include <metal_stdlib>\nusing namespace metal;\n";
    source.append(metalVertexType)
        .append(metalVaryingType)
        .append(metalMeshInstances)
        .append(metalCanvasInstanceType)
        .append(metalCanvasVaryingType)
        .append(metalDeformation)
        .append(metalScreenLightingOutputs)
        .append("#define NXR_RENDER_MULTISAMPLE_SRGB\n")
        .append(kMetalNeutralShading)
        .append(kMetalAcesShading)
        .append(kMetalFogShading)
        .append(kMetalSceneRasterShading)
        .append(metalShaderFunctions);
    /*
     * A generated material library supplies one lit fragment entry. The device library
     * already owns the scene primitives, fullscreen effects and screen lighting passes.
     */
    if (screenOutputs) {
        source.append(MetalLitShaderSource(response, interpret, layered, screenOutputs));
        return source;
    }
    source.append(metalPoints)
        .append(metalVolume)
        .append(metalGaussian)
        .append(kMetalWideLineCapShading)
        .append(metalWideLine)
        .append(metalFxaaFragment)
        .append(kMetalPostNoiseShading)
        .append(metalColorEffects)
        .append(metalHalftone)
        .append(metalBokehFragment)
        .append(MetalOcclusionSource())
        .append(MetalOcclusionSource(true))
        .append(metalTransition)
        .append(metalRenderPixelated)
        .append(metalOutline)
        .append(metalLutFragment)
        .append(metalSmaaWeights)
        .append(metalUnrealBloomComposite)
        .append(metalDepthPreview)
        .append(metalOutputFragment)
        .append(MetalLitShaderSource(response, interpret, layered))
        .append(metalReflectionHistoryInputs)
        .append(kMetalReflectionHistoryShading)
        .append(kMetalWorldReflectionShading)
        .append(kMetalRoughReflectionSampling)
        .append(metalScreenSpaceReflections)
        .append(metalEmissiveLight)
        .append(metalScreenSpaceIndirectLight)
        .append(metalIndirectHistoryInputs)
        .append(kMetalIndirectHistoryKernel)
        .append(metalIndirectHistoryMain)
        .append(metalHorizonOcclusionInputs)
        .append(kMetalHorizonOcclusionShading)
        .append(kMetalHorizonOcclusionFilter)
        .append(metalScreenSpaceAmbientOcclusion);
    return source;
}

}  // namespace XOS::Nerion::Detail
#endif
