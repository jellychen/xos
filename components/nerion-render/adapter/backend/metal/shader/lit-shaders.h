/**
 * @file lit-shaders.h
 * @brief Bind Metal lighting functions to the vertex and fragment entry points.
 */

#ifndef NXR_RENDER_ADAPTER_METAL_LIT_SHADERS_H
#define NXR_RENDER_ADAPTER_METAL_LIT_SHADERS_H

#include "basic-cube-shading.h"
#include "depth-material-shading.h"
#include "environment-box-shading.h"
#include "environment-shadow-shading.h"
#include "matcap-shading.h"
#include "material-program.h"
#include "closure-occlusion.h"
#include "closure-program.h"
#include "closure-raycast.h"
#include "direct-sample.h"
#include "pbr-shading.h"
#include "punctual-light-shading.h"
#include "rect-area-shading.h"
#include "scene-lighting-type.h"
#include "shadow-material-shading.h"
#include "sprite-shading.h"
#include "toon-shading.h"
#include "transmission-shading.h"
#include "lit-shading.h"
#include "normal-shaders.h"
#include "lit-varying-msl.h"
#include "shadow-shading.h"
#include "../../../scene-lighting.h"
#include "../../../shadow-uniforms.h"

#include <string>
#include <bit>
#include <optional>

namespace XOS::Nerion::Detail {

/**
 * @brief Assemble the Metal entry points and declarations for the lit pipeline.
 * @param response Material program layout or null for a shared library.
 * @param interpret Share a register interpreter across heterogeneous programs.
 * @param layered Evaluate independent SVM closures in a single forward draw.
 * @param screenOutputs One attachment mask for a material library, empty for the device library.
 * @return MSL declarations and entry points for the forward stages.
 */
inline std::string MetalLitShaderSource(
    const ViewResponse*     response,
    bool                    interpret,
    bool                    layered,
    std::optional<unsigned> screenOutputs = std::nullopt) {
    // Convert Metal's down-screen Y derivative into the common up-screen convention.
    std::string source = R"msl(
#if __METAL_VERSION__ >= 230
#include <metal_interpolate>
#endif
#define NXR_RENDER_CONSTANT constant
#define NXR_RENDER_AREA_PARAMETERS constant uint* areaWords,
#define NXR_RENDER_AREA_ARGUMENTS areaWords,
#define NXR_RENDER_AREA_VIEW constant Lighting& lighting,
#define NXR_RENDER_AREA_ACCUMULATOR thread float3&
#define NXR_RENDER_DX dfdx
#define NXR_RENDER_DY(value) (-dfdy(value))
#define NXR_RENDER_SAMPLE(map,coord) (map.sample(map##Sampler,coord))
#define NXR_RENDER_MATCAP_PARAMETERS texture2d<float> propertyMap, sampler propertyMapSampler, texture2d<float> aoMap, sampler aoMapSampler,
#define NXR_RENDER_MATCAP_ARGUMENTS propertyMap, propertyMapSampler, aoMap, aoMapSampler,
#define NXR_RENDER_BASE_ALPHA_PARAMETERS texture2d<float> baseMap, sampler baseMapSampler, texture2d<float> aoMap, sampler aoMapSampler,
#define NXR_RENDER_BASE_ALPHA_ARGUMENTS baseMap, baseMapSampler, aoMap, aoMapSampler,
#define NXR_RENDER_TOON_PARAMETERS texture2d<float> specularColorMap, sampler specularColorMapSampler,
#define NXR_RENDER_TOON_ARGUMENTS specularColorMap, specularColorMapSampler,
#define NXR_RENDER_DATA_PARAMETERS texture2d<float> dataMap, sampler dataMapSampler,
#define NXR_RENDER_DATA_ARGUMENTS dataMap, dataMapSampler,
#define NXR_RENDER_DATA_NATIVE(uv) NXR_RENDER_SAMPLE(dataMap,uv)
#define NXR_RENDER_DATA_NATIVE_LOD(uv,lod) dataMap.sample(dataMapSampler,uv,level(lod))
#define NXR_RENDER_DATA_READ(pixel) dataMap.read(uint2(pixel))
#if __METAL_VERSION__ >= 230
#define NXR_RENDER_DATA_LOD(uv,extent) dataMap.calculate_unclamped_lod(dataMapSampler, (uv) * float2(extent) / float2(dataMap.get_width(), dataMap.get_height()))
#endif
#define NXR_RENDER_SAMPLE_DATA(slot,uv) NxrDataSample(NXR_RENDER_DATA_ARGUMENTS uv, material[53+(slot)], int(material[60].x), int(material[60+((slot)+1)/4][((slot)+1)%4]))
#define NXR_RENDER_DFG(uv) NxrDfgLookup(dfgMap.sample(radianceSampler, uv, level(0)))
#define NXR_RENDER_MAP_UV(slot) NxrTextureUv(uv01, uv23, material[11+2*(slot)], material[12+2*(slot)])
#define NXR_RENDER_ALPHA_UV NxrTextureUv(uv01, uv23, material[62], material[63])
// The normal and bump routines accept native raster gradients, with Y pointing down.
#if __METAL_VERSION__ >= 230
#define NXR_RENDER_SAMPLE_VOLUME(map,coord,grad) (map.sample(map##Sampler,coord,gradient2d((grad).xy,(grad).zw)))
#define NXR_RENDER_POSITION_GRADIENT \
    NxrPrimitivePositionGradient(input.worldPosition, worldPosition, worldNormalAndClipW.w, edgeW, lane)
#define NXR_RENDER_UV_GRADIENT(slot,coord) \
    NxrMaterialGradient(input.uv01, input.uv23, uv01, uv23, material[11+2*(slot)], \
                        material[12+2*(slot)], worldNormalAndClipW.w, edgeW, lane)
#else
#define NXR_RENDER_SAMPLE_VOLUME(map,coord,grad) NXR_RENDER_SAMPLE(map,coord)
#define NXR_RENDER_POSITION_GRADIENT float2x3(dfdx(worldPosition), dfdy(worldPosition))
#define NXR_RENDER_UV_GRADIENT(slot,coord) float4(dfdx(coord), dfdy(coord))
#endif
#define NXR_RENDER_TRANSFORM_NORMAL(value) ((normalMatrix * float4((value), 0.0)).xyz)
#define NXR_RENDER_DISCARD() discard_fragment()
#define NXR_RENDER_MAY_TRANSMIT nxrMayTransmit
#define NXR_RENDER_ALPHA_TEST nxrAlphaTest
#define NXR_RENDER_CLEARCOAT
#define NXR_RENDER_BACKDROP_SIZE(lod) float2(backdropMap.get_width(uint(lod)), backdropMap.get_height(uint(lod)))
#define NXR_RENDER_BACKDROP_SAMPLE(uv,lod) (backdropMap.sample(radianceSampler, float2((uv).x, 1.0-(uv).y), level(lod)))
#define NXR_RENDER_BACKDROP_PARAMETERS texture2d<float> backdropMap, sampler radianceSampler,
#define NXR_RENDER_BACKDROP_ARGUMENTS backdropMap, radianceSampler,
#define NXR_RENDER_RECEIVE_SHADOWS nxrReceiveShadows
#define NXR_RENDER_SHADOW_DISK(a,b,c,d,e) {a,b,c,d,e}
#define NXR_RENDER_SHADOW_PARAMETERS constant ShadowData& shadowData, depth2d<float> shadowMap,
#define NXR_RENDER_SHADOW_ARGUMENTS shadowData, shadowMap,
#define NXR_RENDER_SHADOW_UV_Y(y) (0.5 - (y) * 0.5)
#define NXR_RENDER_SHADOW_OFFSET_Y(y) (-(y))
#define NXR_RENDER_SHADOW_COMPARE(uv,depth) shadowMap.sample_compare(nxrShadowSampler, uv, depth)
#define NXR_RENDER_SHADOW_READ(uv) NxrReadBlockerDepth(shadowMap, uv)
#define NXR_RENDER_SHADOW_PIXEL float2(input.position.x, shadowData.raster.x - input.position.y)
constant bool nxrAlphaTest [[function_constant(0)]];
constant bool nxrMayTransmit [[function_constant(1)]];
constant bool nxrReceiveShadows [[function_constant(2)]];
constant bool nxrHasClearcoat [[function_constant(3)]];
constant bool nxrHasSubstrateEffects [[function_constant(4)]];
// Each material model specializes before Metal compiles the render pipeline.
constant bool nxrPbrMaterial [[function_constant(5)]];
constexpr sampler nxrShadowSampler(address::clamp_to_edge, filter::linear, compare_func::less_equal);

/*
 * Blocker search only needs the nearest stored depth. An integer load retains the
 * point-clamp lookup while leaving a sampler available for stacked PBR extensions.
 */
float NxrReadBlockerDepth(depth2d<float> shadowMap, float2 uv) {
    const uint2 extent = uint2(shadowMap.get_width(), shadowMap.get_height());
    return shadowMap.read(min(uint2(clamp(uv, 0.0, 1.0) * float2(extent)), extent - 1));
}
)msl";
    source += "#define NXR_RENDER_MAX_LIGHTS " + std::to_string(SceneLighting::capacity_) + '\n';
    source += "#define NXR_RENDER_SHADOW_FACES " + std::to_string(ShadowUniforms::capacity_) + '\n';
    source.append(metalLitVaryingType)
        .append(kMetalLitLightingType)
        .append(kMetalShadowLightingType)
        .append(kMetalLitNormalFunctions)
        .append(MetalMaterialFunctions(response, interpret, layered))
        .append(layered ? kMetalClosureOcclusion : "")
        .append(layered ? kMetalClosureRaycast : "")
        .append(layered ? MetalClosureProgram() : "")
        .append(kMetalMaterialDataSampling)
        .append(kMetalPbrShadingFunctions)
        .append(kMetalLitDfgSampling)
        .append(kMetalPbrEnvironmentAlbedo)
        .append(metalLitEnvironmentSampling)
        .append(kMetalBasicCubeShading)
        .append(kMetalEnvironmentBoxShading)
        .append(kMetalTransmissionShadingFunctions)
        .append(kMetalMatcapShading)
        .append(kMetalToonShading)
        .append(kMetalPunctualLightShading)
        .append(R"msl(
float4 NxrAreaMatrix(constant uint* areaWords, int index) {
    int word = index * 2;
    return float4(float2(as_type<half2>(areaWords[word])),
                  float2(as_type<half2>(areaWords[word + 1])));
}

float2 NxrAreaFresnel(constant uint* areaWords, int index) {
    return float2(as_type<half2>(areaWords[8192 + index]));
}
)msl")
        .append(kMetalRectAreaShading)
        .append(kMetalDirectSample)
        .append(kMetalShadowLightingFunctions)
        .append(kMetalRectAreaContribution)
        .append(kMetalEnvironmentShadowShading)
        .append(kMetalShadowMaterialShading)
        .append(kMetalDepthMaterialShading)
        .append(kMetalSpriteShading)
        .append(R"msl(
#if __METAL_VERSION__ >= 230
struct LitFragmentVarying {
    float4 position [[position]];
    interpolant<float2, interpolation::perspective> uv;
    interpolant<float3, interpolation::perspective> worldPosition;
    interpolant<float4, interpolation::perspective> worldNormalAndClipW;
    float4 worldTangent;
    float3 worldBitangent;
    interpolant<float4, interpolation::perspective> uv01;
    interpolant<float4, interpolation::perspective> uv23;
    interpolant<float4, interpolation::perspective> volumeUv;
    float4 vertexColor;
    float2 clipDepth;
    float3 hashPosition;
    float2 cornerWeights;
    float3 generatedDirection;
    float4 layerColor;
    float3 graphTangent;
};
#else
using LitFragmentVarying = LitVarying;
#endif

// Emit the same world frame for either rigid instances or deformed standalone meshes.
inline LitVarying NxrLitVertexOutput(
    uint vertexId, float3 sourcePosition, float3 displaced, float3 normal, float3 tangent, float tangentSign,
    float4 vertexColor, float4 instanceColor, float4 uv01, float4 uv23, float4x4 transform,
    float4x4 model, float4x4 normalMatrix, constant float4* controls,
    constant float4* uvRows, texture2d<float> displacementMap, sampler displacementSampler) {
    const float4 heightControls = controls[0];
    if (heightControls.w > 0.0 && dot(normal, normal) > 0.0) {
        float2 displacementUv = NxrTextureUv(uv01, uv23, uvRows[10], uvRows[11]);
        float height = displacementMap.sample(displacementSampler, displacementUv, level(0)).r;
        displaced += normalize(normal) * (height * heightControls.y + heightControls.z);
    }
    const float4 position = float4(displaced, 1.0);
    const float4 clipPosition = transform * position;
    const float3 worldPosition = (model * position).xyz;
    const float3 transformedNormal = NxrUnit((normalMatrix * float4(normal, 0.0)).xyz);
    // Resolve the two optical UVs before interpolation so their stable gradients can be
    // recovered independently in the fragment stage.
    float4 volumeUv(
        NxrTextureUv(uv01, uv23, uvRows[12], uvRows[13]),
        NxrTextureUv(uv01, uv23, uvRows[14], uvRows[15]));
    float4 transformedTangent((model * float4(tangent, 0.0)).xyz, tangentSign * normalMatrix[3][3]);
    float3 bitangent(0.0);
    if (heightControls.x > 0.0 && abs(transformedTangent.w) > 0.5) {
        // The other materials keep their original tangent interpolation.
        transformedTangent.xyz = NxrUnit(transformedTangent.xyz);
        bitangent = NxrUnit(cross(transformedNormal, transformedTangent.xyz)) * transformedTangent.w;
    }
    // Basic uses the tangent interpolants for the cube rays, keeping its guide normal intact.
    const float4 cube = controls[1];
    if (cube.z > 0.0 && cube.x != 0.0) {
        const float3 incident = NxrBasicCubeIncident(worldPosition, controls[2]);
        transformedTangent.xyz = NxrBasicCubeRay(incident, transformedNormal, cube);
        if ((int(cube.w) & 9) == 9) {
            bitangent = refract(incident, -transformedNormal, cube.y);
        }
    }
    float2 centered = sourcePosition.xy - float2(uvRows[3].w, uvRows[5].w);
    float2 unitOffset = centered * float2(uvRows[7].w, uvRows[9].w);
    float3 axis = (model * float4(-unitOffset.y, unitOffset.x, 0, 0)).xyz;
    uint corner = vertexId % 3u;
    float2 bary = float2(corner == 0u, corner == 1u);
    float4 tint = uvRows[11].w > 0 ? instanceColor : instanceColor * vertexColor;
    return {clipPosition, NxrTextureUv(uv01, uv23, uvRows[0], uvRows[1]), worldPosition,
            float4(transformedNormal, clipPosition.w), transformedTangent, bitangent,
            uv01, uv23, volumeUv, tint, clipPosition.zw, sourcePosition, bary, axis, vertexColor,
            NxrUnit((normalMatrix * float4(tangent,0.0)).xyz)};
}

vertex LitVarying LitVertex(uint index [[vertex_id]], device const Vertex* vertices [[buffer(0)]],
                            constant float4x4& transform [[buffer(1)]],
                            constant float4x4& model [[buffer(2)]],
                            constant float4x4& normalMatrix [[buffer(3)]],
                            constant float4* controls [[buffer(4)]],
                            device const SkinVertex* influences [[buffer(5)]],
                            constant float4x4* jointMatrices [[buffer(6)]],
                            constant uint& skinned [[buffer(7)]],
                            constant uint& morphCount [[buffer(8)]],
                            constant uint4* morphEntries [[buffer(9)]],
                            device const float4* morphDeltas [[buffer(10)]],
                            device const packed_float2* secondary [[buffer(11)]],
                            device const packed_float4* colors [[buffer(12)]],
                            constant float4* uvRows [[buffer(13)]],
                            texture2d<float> displacementMap [[texture(0)]],
                            sampler displacementSampler [[sampler(0)]]) {
    const Vertex v = vertices[index];
    float3 displaced = float3(v.position);
    float3 normal = float3(v.normal);
    float3 tangent = float3(v.tangent.xyz);
    float4 uv01, uv23;
    NxrVertexUvs(index, float2(v.uv), secondary, uvRows[1].w, uv01, uv23);
    float4 color = NxrVertexColor(index, colors, uvRows[1].w);
    NxrApplyMorph(index, morphCount, morphEntries, morphDeltas, displaced, normal, tangent, color);
    if (skinned != 0) {
        const float4x4 skin = NxrSkinMatrix(influences[index], jointMatrices);
        displaced = (skin * float4(displaced, 1.0)).xyz;
        normal = (skin * float4(normal, 0.0)).xyz;
        tangent = (skin * float4(tangent, 0.0)).xyz;
    }
    return NxrLitVertexOutput(index, float3(v.position), displaced, normal, tangent, v.tangent.w,
        color, float4(1), uv01, uv23, transform, model, normalMatrix,
        controls, uvRows, displacementMap, displacementSampler);
}

vertex LitVarying InstancedLitVertex(uint index [[vertex_id]], uint instance [[instance_id]],
                            device const Vertex* vertices [[buffer(0)]],
                            constant float4* controls [[buffer(4)]],
                            constant uint4* entries [[buffer(9)]],
                            device const float4* deltas [[buffer(10)]],
                            device const packed_float2* secondary [[buffer(11)]],
                            device const packed_float4* colors [[buffer(12)]],
                            constant float4* uvRows [[buffer(13)]],
                            device const float4* instances [[buffer(14)]],
                            constant float4* instanceStream [[buffer(15)]],
                            texture2d<float> displacementMap [[texture(0)]],
                            sampler displacementSampler [[sampler(0)]]) {
    const Vertex v = vertices[index];
    const NxrRasterInstance placement = NxrLoadInstance(instances, instanceStream, instance);
    float3 position = float3(v.position);
    float3 normal = float3(v.normal);
    float3 tangent = float3(v.tangent.xyz);
    float4 color = NxrVertexColor(index, colors, uvRows[1].w);
    uint2 morph = as_type<uint2>(placement.normal[3].xy);
    if (morph.y != 0) {
        NxrApplyMorph(index, morph.y, entries + morph.x, deltas, position, normal, tangent, color);
    }
    float4 uv01, uv23;
    NxrVertexUvs(index, float2(v.uv), secondary, uvRows[1].w, uv01, uv23);
    return NxrLitVertexOutput(index, float3(v.position), position, normal, tangent, v.tangent.w,
        color, placement.tint, uv01, uv23,
        NxrInstanceClip(placement.transform, instanceStream[0].xy), placement.model, placement.normal, controls,
        uvRows, displacementMap, displacementSampler);
}

struct NxrShadowInstance {
    float4x4 transform;
    uint4 morph;
};

vertex float4 ShadowInstancesVertex(uint index [[vertex_id]], uint slot [[instance_id]],
                      device const Vertex* vertices [[buffer(0)]],
                      constant NxrShadowInstance* placements [[buffer(14)]],
                      constant uint4* influences [[buffer(9)]],
                      device const float4* deltas [[buffer(10)]]) {
    const NxrShadowInstance item = placements[slot];
    float3 position = float3(vertices[index].position);
    for (uint i = 0; i < item.morph.y; ++i) {
        const uint4 record = influences[item.morph.x + i];
        position += NxrMorphDelta(deltas, index, record.x) * as_type<float>(record.w);
    }
    return item.transform * float4(position, 1.0);
}

fragment void ShadowClip(LitVarying input [[stage_in]],
                         constant NxrRasterMaterial& rasterMaterial [[buffer(5)]]) {
    if (NxrSceneClipped(input.position, rasterMaterial.clipping)) {
        discard_fragment();
    }
}

fragment void ShadowMask(LitVarying input [[stage_in]],
                         constant NxrRasterMaterial& rasterMaterial [[buffer(5)]],
                         constant float4& coverage [[buffer(0)]],
                         constant float4* alphaUv [[buffer(1)]],
                         texture2d<float> baseMap [[texture(0)]],
                         sampler baseMapSampler [[sampler(0)]],
                         texture2d<float> alphaMap [[texture(1)]],
                         sampler alphaMapSampler [[sampler(1)]]) {
    if (NxrSceneClipped(input.position, rasterMaterial.clipping)) {
        discard_fragment();
    }
    float alpha = baseMap.sample(baseMapSampler, input.uv).a * input.vertexColor.a * coverage.x;
    if (coverage.z > 0.0) {
        float2 uv = NxrTextureUv(input.uv01, input.uv23, alphaUv[0], alphaUv[1]);
        alpha *= alphaMap.sample(alphaMapSampler, uv).g;
    }
    if (alpha < coverage.y) {
        discard_fragment();
    }
}

)msl");
    source.append(metalNormalShaders);
    // Both entry points evaluate the same textures, deformed normals, and lighting.
    if (layered) {
        source.append("#define NXR_RENDER_LAYERED\n");
    }
    constexpr std::string_view fragmentParameters = R"msl(
(LitFragmentVarying input [[stage_in]], bool front [[front_facing]],
#ifdef NXR_RENDER_LAYERED
                            constant float4* root [[buffer(0)]],
                            const device NxrClosureImage* images [[buffer(7)]],
#else
                            constant float4* material [[buffer(0)]],
#endif
                            constant Lighting& lighting [[buffer(1)]],
                            constant NxrRasterMaterial& rasterMaterial [[buffer(5)]],
                            constant float4x4& normalMatrix [[buffer(2)]],
                            constant ShadowData& shadowData [[buffer(3), function_constant(nxrReceiveShadows)]],
                            constant uint* areaWords [[buffer(6)]],
                            texture2d<float> baseMap [[texture(0)]],
                            texture2d<float> propertyMap [[texture(1)]],
                            texture2d<float> surfaceMap [[texture(2)]],
                            texture2d<float> emissiveMap [[texture(3)]],
                            texture2d<float> aoMap [[texture(4)]],
                            texture2d<float> dfgMap [[texture(5)]],
                            texture2d<float> environmentMap [[texture(6)]],
                            texture2d<float> transmissionMap [[texture(7)]],
                            texture2d<float> thicknessMap [[texture(8)]],
                            texture2d<float> backdropMap [[texture(9)]],
                            depth2d<float> shadowMap [[texture(10), function_constant(nxrReceiveShadows)]],
                            texture2d<float> specularIntensityMap [[texture(11)]],
                            texture2d<float> specularColorMap [[texture(12)]],
                            texture2d<float> clearcoatMap [[texture(13), function_constant(nxrHasClearcoat)]],
                            texture2d<float> clearcoatRoughnessMap [[texture(14), function_constant(nxrHasClearcoat)]],
                            texture2d<float> clearcoatNormalMap [[texture(15), function_constant(nxrHasClearcoat)]],
                            texture2d<float> dataMap [[texture(16), function_constant(nxrHasSubstrateEffects)]],
                            sampler dataMapSampler [[sampler(5), function_constant(nxrHasSubstrateEffects)]],
                            sampler baseMapSampler [[sampler(0)]],
                            sampler propertyMapSampler [[sampler(1)]],
                            sampler surfaceMapSampler [[sampler(2)]],
                            sampler emissiveMapSampler [[sampler(3)]],
                            sampler aoMapSampler [[sampler(4)]],
                            sampler environmentMapSampler [[sampler(6)]],
                            sampler transmissionMapSampler [[sampler(7)]],
                            sampler thicknessMapSampler [[sampler(8)]],
                            sampler specularIntensityMapSampler [[sampler(11)]],
                            sampler specularColorMapSampler [[sampler(12)]],
                            sampler clearcoatMapSampler [[sampler(13), function_constant(nxrHasClearcoat)]],
                            sampler clearcoatRoughnessMapSampler [[sampler(14), function_constant(nxrHasClearcoat)]],
                            sampler clearcoatNormalMapSampler [[sampler(15), function_constant(nxrHasClearcoat)]]) {
    bool alphaToCoverage = rasterMaterial.coverage.x > 0.0;
    float clipCoverage = NxrCameraCoverage(
        input.position, lighting.raster.clipping, rasterMaterial.clipping, alphaToCoverage);
    if (clipCoverage == 0.0) {
        discard_fragment();
    }
    // The BRDF lookup, view radiance atlas and transmission backdrop use fixed linear clamp.
    // Sharing the sampler leaves room for all three coating maps when shadows are enabled.
    constexpr sampler radianceSampler(address::clamp_to_edge, filter::linear, mip_filter::linear);
#if __METAL_VERSION__ >= 230
    const float4 uv01 = input.uv01.interpolate_at_center(), uv23 = input.uv23.interpolate_at_center();
    const float3 worldPosition = input.worldPosition.interpolate_at_center();
    const float2 uv = input.uv.interpolate_at_center();
    const float4 volumeUv = input.volumeUv.interpolate_at_center();
    const float4 worldNormalAndClipW = input.worldNormalAndClipW.interpolate_at_center();
#else
    const float4 uv01 = input.uv01, uv23 = input.uv23;
    const float3 worldPosition = input.worldPosition;
    const float2 uv = input.uv;
    const float4 volumeUv = input.volumeUv;
    const float4 worldNormalAndClipW = input.worldNormalAndClipW;
#endif
    const float3 worldNormal = worldNormalAndClipW.xyz;
    const float4 worldTangent = input.worldTangent;
    const float3 worldBitangent = input.worldBitangent;
    const float face = front ? 1.0 : -1.0;
)msl";
    // Keep color evaluation identical across the plain, single-effect, and combined pipelines.
    constexpr std::string_view macros[] = {
        "NXR_RENDER_RECORD_REFLECTION", "NXR_RENDER_RECORD_DIFFUSE", "NXR_RENDER_RECORD_AMBIENT"};
    constexpr std::string_view responses[] = {"specular", "diffuseResponse", "ambientResponse"};
    /*
     * Generated programs need only the requested attachment layout. The fixed device
     * library serves every view, including views with different screen lighting passes.
     */
    const unsigned first = screenOutputs.value_or(0);
    const unsigned end   = screenOutputs ? first + 1 : 8;
    for (unsigned mask = first; mask < end; ++mask) {
        // A negative roughness marks sources whose emission is evaluated in world space.
        std::string outputs =
            mask ? "{color, float4(normal, material[5].z > 0.0 ? -roughness : roughness)" : "color";
        std::string declarations;
        for (unsigned i = 0; i < std::size(macros); ++i) {
            source.append("#define ").append(macros[i]).append("(value)");
            if ((mask & (1u << i)) != 0) {
                source.append(" ")
                    .append(responses[i])
                    .append(
                        layered ? " += float4((value) * closureWeight, 0)"
                                : " = float4(value, 1.0)");
                outputs.append(", ").append(responses[i]);
                declarations.append("    float4 ")
                    .append(responses[i])
                    .append(layered ? "(0, 0, 0, 1);\n" : "(0.0);\n");
            }
            source.append("\n");
        }
        if (mask) {
            outputs.append("}");
        }
        source.append("#define NXR_RENDER_OUTPUT(color) return ")
            .append(outputs)
            .append("\n")
            .append("fragment ")
            .append(mask ? "ScreenSurfaceOutput" + std::to_string(std::popcount(mask)) : "float4")
            .append(" LitScreenFragment")
            .append(std::to_string(mask))
            .append(fragmentParameters)
            .append(declarations)
            .append(kMetalLitShadingBody)
            .append("}\n#undef NXR_RENDER_OUTPUT\n");
        for (const auto macro : macros) {
            source.append("#undef ").append(macro).append("\n");
        }
    }

    /*
     * Sky entry points always come from the fixed device library.
     */
    if (screenOutputs) {
        return source;
    }
    for (unsigned count = 0; count <= 3; ++count) {
        source.append("fragment ")
            .append(count ? "ScreenSurfaceOutput" + std::to_string(count) : "float4")
            .append(" SkyFragment")
            .append(std::to_string(count))
            .append(R"msl(
(LitFragmentVarying input [[stage_in]],
 constant const float4* material [[buffer(0)]],
 constant Lighting& lighting [[buffer(1)]],
 texture2d<float> environmentMap [[texture(6)]]) {
    constexpr sampler radianceSampler(address::clamp_to_edge, filter::linear, mip_filter::linear);
#if __METAL_VERSION__ >= 230
    const float3 ray = input.worldPosition.interpolate_at_center();
#else
    const float3 ray = input.worldPosition;
#endif
    NxrRadianceLayout atlas = NxrRadianceAtlas(environmentMap, material[10].w < 0.0);
    float4 rotation = float4(material[10].yz, material[9].zw);
    float mode = material[9].y;
    float bandPosition = mode * (2.0 - mode) * atlas.lastBand;
    if (mode < 0.0) {
        /*
         * Differentiate the continuous cube surface before unfolding faces into tiles.
         * Adjacent pixels straddling a seam must not select the coarsest sky level.
         */
        float3 direction = NxrEnvironmentRay(ray, rotation);
        float3 axis = abs(direction);
        float3 surface = direction * (0.5 * atlas.base / max(max(axis.x, axis.y), max(axis.z, 1e-8)));
        float3 dx = dfdx(surface);
        float3 dy = dfdy(surface);
        atlas.lastBand = -mode;
        float area = max(dot(dx, dx), dot(dy, dy));
        bandPosition = min(0.5 * log2(max(1.0, area)), atlas.lastBand);
    }
    float3 sky = NxrEnvironmentBands(environmentMap, radianceSampler, ray, bandPosition, rotation, atlas);
    const float4 color = NxrFogged(float4(sky * material[10].x, 1.0), lighting.raster.fog, 1.0);
)msl");
        if (count == 0) {
            source.append("    return color;\n}\n");
            continue;
        }
        source.append("    return {color, float4(0.0, 0.0, 0.0, 1.0)");
        for (unsigned guide = 0; guide < count; ++guide) {
            source.append(", float4(0.0)");
        }
        source.append("};\n}\n");
    }
    return source;
}

}  // namespace XOS::Nerion::Detail
#endif
