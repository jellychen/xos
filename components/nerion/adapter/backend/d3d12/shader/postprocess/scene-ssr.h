/**
 * @file scene-ssr.h
 * @brief Adapt the common screen reflection kernels to native D3D12 resources.
 */

#ifndef NXR_ADAPTER_D3D12_SHADER_POSTPROCESS_SCENE_SSR_H
#define NXR_ADAPTER_D3D12_SHADER_POSTPROCESS_SCENE_SSR_H

#include "../../../../glsl-screen-reflections.h"
#include "../../../../reflection-history-shading.h"
#include "../../../../rough-reflection-sampling.h"
#include "../../../../world-reflection-shading.h"
#include "../environment.h"

#include <string>

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Assemble either the specular trace or its full-resolution temporal resolve.
 * @param source Fullscreen vertex program, color input and immutable samplers.
 * @param composite True for reconstruction from the current signed correction atlas.
 */
inline void AppendSceneReflections(std::string& source, bool composite) {
    if (composite) {
        source.append("#define NXR_SSR_COMPOSITE\n#define NXR_SSR_STAGE SceneSsrResolveFragment\n");
    } else {
        source.append("#define NXR_SSR_STAGE SceneSsrTraceFragment\n");
    }

    /*
     * Source color occupies the fullscreen shader's existing t0 binding.
     * World emitter records use a root SRV, leaving the texture tables homogeneous.
     */
    source.append("#define NXR_ENVIRONMENT_REGISTER t20\n")
        .append(kEnvironmentShader)
        .append(R"hlsl(
Texture2D<float4> depthImage : register(t1);
Texture2D<float4> normalImage : register(t10);
Texture2D<float4> responseImage : register(t11);
Texture2D<float4> previousImage : register(t21);
ByteAddressBuffer reflectionRecords : register(t2);

cbuffer SceneReflectionControls : register(b1) {
    column_major float4x4 reflectionWorldToClip;
    column_major float4x4 reflectionClipToWorld;
    float4 reflectionCamera;
    float4 reflectionEnvironment;
    float4 trace;
    float4 weights;
    float4 environmentBox[3];
    column_major float4x4 previousProjection;
    float4 previousEyeWeight;
    float4 eye;
    float4 emitterBounds[2];
};

#define vec2 float2
#define vec3 float3
#define vec4 float4
#define ivec2 int2
#define inversesqrt rsqrt
#define fract frac
#define mix lerp
#define worldToClip reflectionWorldToClip
#define clipToWorld reflectionClipToWorld
#define camera reflectionCamera
#define environment reflectionEnvironment
#define sceneImage image
#define environmentImage environmentAtlas
#define texelFetch(source, pixel, level) source.Load(int3(pixel, level))
#define textureLod(source, uv, level) source.SampleLevel(linearClamp, uv, level)
#define NXR_HLSL_REFLECTION
#define NXR_REFLECTION_LOOP [loop]
#define NXR_REFLECTION_ENTRY float4 NXR_SSR_STAGE(Varying input) : SV_Target
#define NXR_REFLECTION_OUTPUT(color) return (color)
#define NXR_REFLECTION_PIXEL int2(input.position.xy)
#define NXR_REFLECTION_EXTENT ReflectionExtent()
#define NXR_REFLECTION_XFORM(matrix, position) mul(matrix, position)
#define NXR_REFLECTION_ATLAS_PARAMETER
#define NXR_REFLECTION_COMPOSITE_PARAMETERS
#define NXR_REFLECTION_COMPOSITE_ARGUMENTS
#define NXR_REFLECTION_ATLAS(pixel, size) previousImage.Load(int3(pixel, 0))
#define NXR_REFLECTION_SURFACE(pixel, size) normalImage.Load(int3(pixel, 0))
#define NXR_REFLECTION_RESPONSE(pixel, size) responseImage.Load(int3(pixel, 0)).rgb

int2 ReflectionExtent() {
    uint width, height;
    normalImage.GetDimensions(width, height);
    return int2(width, height);
}

float3 NxrScreenSpecular(float4 response) {
    return response.rgb;
}

float4 NxrReadReflectionEmitter(uint index) {
    return asfloat(reflectionRecords.Load4(index * 16u));
}

#define NxrEnvironmentBoxDirection BoxProjected
#define NxrEnvironmentRadiance(source, ray, roughness, settings) ReflectionEnvironment(ray, roughness, settings)

float3 ReflectionEnvironment(float3 ray, float roughness, float4 settings) {
    uint width, height;
    environmentAtlas.GetDimensions(width, height);
    return EnvironmentRadiance(ray, roughness, settings.yz,
        AtlasLayout(float2(width, height), settings.w < 0.0));
}
)hlsl")
        .append(glslScreenReflectionTools)
        .append(reflectionHistoryShading)
        .append(worldReflectionShading)
        .append(roughReflectionSampling)
        .append(glslScreenReflections);
}

}  // namespace XOS::Nerion::Detail::D3D
#endif
