/**
 * @file shaders.h
 * @brief Embeds GLES shaders for meshes, instanced rectangles, and composition.
 */

#ifndef NXR_ADAPTER_GLES_SHADERS_H
#define NXR_ADAPTER_GLES_SHADERS_H

#include "aces-shading.h"
#include "fog-shading.h"
#include "neutral-shading.h"
#include "scene-raster-shading.h"
#include "texture-uv-kernel.h"
#include "deformation-shader.h"
#include "mesh-instances.h"
#include "../../../scene-raster-uniforms.h"

#include <string>
#include <string_view>

namespace XOS::Nerion::Detail {

#if defined(_WIN32)
/**
 * @brief Apply the source multiplier after fog and output conversion on ANGLE.
 * @param fragment Native fragment source with an optional material block.
 * @return Adjusted source, or an empty string when no blend wrapper is needed.
 */
inline std::string GlesBlendSource(const char* fragment) {
    /*
     * ANGLE rejects constant color and constant alpha in the same RGB equation.
     * Only material programs declare the uniform needed by the wrapper.
     */
    std::string adjusted;
    const std::string_view text{fragment};
    constexpr std::string_view block = "NxrRasterMaterial rasterMaterial;";
    if (const auto pos = text.find(block); pos != text.npos &&
        text.find("out vec4 outputColor;") != text.npos) {
        adjusted = text;
        adjusted.insert(pos + block.size(), " vec4 nxrBlendScale;");
        constexpr std::string_view entry = "void main()";
        adjusted.replace(adjusted.rfind(entry), entry.size(), "void NxrDrawSource()");
        adjusted.append(R"glsl(
void main() {
    NxrDrawSource();
    if (nxrBlendScale.w != 0.0) {
        vec3 rgb = nxrBlendScale.w > 0.0 ? clamp(outputColor.rgb, 0.0, 1.0) : outputColor.rgb;
        outputColor.rgb = rgb * nxrBlendScale.rgb;
    }
}
)glsl");
    }
    return adjusted;
}
#endif

/**
 * @brief Provide the SceneLighting prefix to an unlit fragment stage.
 * @param source GLSL declaring high precision before its uniforms and entry point.
 * @return Source sharing the raster uniform block bound by the scene pass.
 */
inline std::string GlesSceneFragment(std::string source) {
    constexpr std::string_view precision = "precision highp float;\n";
    const auto offset = source.find(precision) + precision.size();
    source.insert(offset, std::string{"#define float3 vec3\n#define float4 vec4\n#define float3x3 mat3\n"
                                     "#define NXR_FOG_BOTTOM_UP\n"
                                     "#define NXR_MULTISAMPLE_SRGB\n"} +
        kGlesNeutralShading + kGlesAcesShading + kGlesFogShading + kGlesSceneRasterShading +
        "layout(std140) uniform SceneRasterBlock { NxrSceneRaster sceneRaster; };\n"
        "layout(std140) uniform RasterMaterialBlock { NxrRasterMaterial rasterMaterial; };\n");
    return source;
}

/**
 * @brief Assemble the unlit vertex stage with the same deformation as the lit stage.
 * @param instanceCapacity Native instance block capacity, or zero for individual draws.
 * @param instanceTexture Whether to use a texture-backed instance stream.
 */
inline std::string GlesMeshVertex(unsigned instanceCapacity = 0, bool instanceTexture = false) {
    // Keep inputs in location order for ANGLE's D3D11 vertex layout with gl_VertexID.
    return R"glsl(#version 300 es
layout(location=0) in vec3 position;
layout(location=1) in vec2 uv;
)glsl" + GlesDeformationSource() +
        GlesMeshInstances(instanceCapacity, instanceTexture) +
        kGlesTextureUv + R"glsl(
uniform vec4 baseUv[2];
uniform mat4 transform;
out vec2 texcoord;
out vec4 interpolatedColor;
out vec3 hashPosition;
#ifdef NXR_REVERSED_DEPTH
out highp float clipDepth;
#endif
void main() {
    hashPosition = position;
#ifdef NXR_MESH_INSTANCES
    NxrRasterInstance instance = NxrLoadInstance(gl_InstanceID, false);
    vec3 displaced = position;
    vec3 normal = vec3(0.0), tangent = vec3(0.0);
    interpolatedColor = vertexColor;
    uvec2 morph = floatBitsToUint(instance.normal[3].xy);
    NxrApplyMorphRange(morph.x, morph.y, displaced, normal, tangent, interpolatedColor);
    gl_Position = NxrInstanceClip(instance.transform) * vec4(displaced, 1.0);
    interpolatedColor *= instance.tint;
#else
    vec3 displaced = position;
    vec3 normal = vec3(0.0);
    vec3 tangent = vec3(0.0);
    interpolatedColor = vertexColor;
    NxrApplyMorph(displaced, normal, tangent, interpolatedColor);
    vec4 local = vec4(displaced, 1.0);
    if (skinned) {
        local = NxrSkinMatrix() * local;
    }
    gl_Position = transform * local;
#endif
#ifdef NXR_REVERSED_DEPTH
    /*
     * Keep the original numerator. Mapping a small distant depth to -1
     * and back for GLES clipping destroys its low bits.
     */
    clipDepth = gl_Position.z;
#endif
    gl_Position.z = 2.0 * gl_Position.z - gl_Position.w;
    bool secondary = baseUv[1].w > 0.0;
    vec4 uv01 = vec4(uv, secondary ? uv1 : vec2(0.0));
    vec4 uv23 = secondary ? vec4(uv2, uv3) : vec4(0.0);
    texcoord = NxrTextureUv(uv01, uv23, baseUv[0], baseUv[1]);
}
)glsl";
}

inline constexpr auto glesMeshFragment = R"glsl(#version 300 es
precision highp float;
in vec2 texcoord;
in vec4 interpolatedColor;
in vec3 hashPosition;
#ifdef NXR_REVERSED_DEPTH
in highp float clipDepth;
#endif
uniform vec4 tint;
uniform float alphaThreshold;
uniform bool noFog;
uniform sampler2D image;
uniform vec4 baseUv[2];
#ifdef NXR_DEPTH_MIRROR
uniform highp sampler2D mirrorDepth;
uniform vec4 planarDepth[3];
#endif
layout(location=0) out vec4 outputColor;
void main() {
#ifdef NXR_REVERSED_DEPTH
    /*
     * Cancel the perspective interpolator's denominator to obtain Z/W.
     * Ordinary variants never write depth and retain early depth testing.
     */
    gl_FragDepth = clamp(clipDepth * gl_FragCoord.w, 0.0, 1.0);
#endif
    bool alphaToCoverage = rasterMaterial.coverage.x > 0.0;
    float clipCoverage = NxrCameraCoverage(
        gl_FragCoord, sceneRaster.clipping, rasterMaterial.clipping, alphaToCoverage);
    if (clipCoverage == 0.0) {
        discard;
    }
    if (baseUv[0].w == -2.0) {
        // The reflected camera mirrors X. Remove beauty jitter to sample its centered capture.
        vec2 source = gl_FragCoord.xy * baseUv[0].xy - baseUv[1].xy;
        vec2 uv = vec2(1.0 - source.x, source.y);
        float alpha = tint.a;
#ifdef NXR_DEPTH_MIRROR
        float depth = texture(mirrorDepth, uv).r;
        vec4 clip = vec4(2.0 * uv - 1.0, depth, 1.0);
        if (depth >= 1.0) {
            // A clear texel still contains background color. Reproject it at the unchanged
            // perspective far plane, since oblique near clipping also changes the far boundary.
            if (planarDepth[2].z <= 0.0 || abs(planarDepth[1].z) < 1e-8) discard;
            clip.z = (planarDepth[2].z - dot(planarDepth[1].xyw, clip.xyw)) / planarDepth[1].z;
        }
        float divisor = dot(planarDepth[1], clip);
        if (divisor <= 0.0) discard;
        float height = max(0.0, dot(planarDepth[0], clip) / divisor);
        float range = abs(planarDepth[2].x);
        if (height > range) discard;
        float fade = planarDepth[2].x > 0.0 ? 1.0 - height / range : 1.0;
        alpha *= planarDepth[2].y * fade * fade;
#endif
        vec3 base = texture(image, uv).rgb;
        vec3 reflected = mix(2.0 * base * tint.rgb, 1.0 - 2.0 * (1.0 - base) * (1.0 - tint.rgb),
            step(vec3(0.5), base));
        outputColor = vec4(reflected * alpha, alpha);
        return;
    }
    vec4 texel = texture(image, texcoord) * interpolatedColor;
    if (rasterMaterial.coverage.z > 0.0) {
        float alpha = tint.a * texel.a * clipCoverage;
        if (alphaToCoverage) {
            alpha = NxrAlphaCoverage(alpha, alphaThreshold);
        }
        float threshold = NxrAlphaHashThreshold(hashPosition);
        if (alpha < threshold || (!alphaToCoverage && alpha < alphaThreshold)) {
            discard;
        }
        float visibility = NxrFogVisibility(gl_FragCoord, sceneRaster.fog, noFog);
        bool blend = rasterMaterial.coverage.y > 0.0;
        outputColor = NxrCoverageColor(vec4(texel.rgb * tint.rgb, blend ? alpha : 1.0),
                                       sceneRaster.fog, visibility, blend);
        return;
    }
    if (alphaToCoverage) {
        float coverage = tint.a * clipCoverage * (alphaThreshold == -1.0 ? 1.0 : texel.a);
        float alpha = NxrAlphaCoverage(coverage, alphaThreshold);
        if (alpha == 0.0) {
            discard;
        }
        float visibility = NxrFogVisibility(gl_FragCoord, sceneRaster.fog, noFog);
        outputColor = NxrCoverageColor(vec4(texel.rgb * tint.rgb, alpha), sceneRaster.fog,
                                       visibility, rasterMaterial.coverage.y > 0.0);
        return;
    }
    // Compare original coverage before applying opacity so fading keeps the cutout shape.
    if (texel.a < alphaThreshold) {
        discard;
    }
    float alpha = tint.a * (alphaThreshold < -1.0 ? texel.a : 1.0);
    float visibility = NxrFogVisibility(gl_FragCoord, sceneRaster.fog, noFog);
    outputColor = NxrUnlitFogged(vec4(texel.rgb * tint.rgb, alpha), sceneRaster.fog, visibility);
}
)glsl";

/**
 * @brief Expands each packed Canvas2D instance into four triangle-strip vertices.
 */
inline constexpr auto glesCanvasVertex = R"glsl(#version 300 es
layout(location=0) in vec4 bounds;
layout(location=1) in vec4 color;
out vec4 tint;
void main() {
    vec2 corner = vec2(gl_VertexID & 1, gl_VertexID >> 1);
    gl_Position = vec4(bounds.xy + corner * bounds.zw, 0.0, 1.0);
    tint = color;
}
)glsl";

/**
 * @brief Writes a linear premultiplied rectangle fill.
 */
inline constexpr auto glesCanvasFragment = R"glsl(#version 300 es
precision highp float;
in vec4 tint;
out vec4 outputColor;
void main() {
    outputColor = vec4(tint.rgb * tint.a, tint.a);
}
)glsl";

inline constexpr auto glesCompositeVertex = R"glsl(#version 300 es
out vec2 texcoord;
void main() {
    texcoord = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    gl_Position = vec4(texcoord * 2.0 - 1.0, 0.0, 1.0);
}
)glsl";

inline constexpr auto glesCompositeFragment = R"glsl(#version 300 es
precision highp float;
in vec2 texcoord;
uniform vec4 filters;
uniform sampler2D image;
out vec4 outputColor;
void main() {
    vec4 color;
    vec2 offset = filters.zw;
    /*
     * Eevee Film uses a Gaussian fit of the Blackman-Harris reconstruction
     * filter. A radius of 1.5 pixels limits the gather to a 3 by 3 footprint.
     * Keep the ordinary composite on its single filtered texture lookup.
     */
    if (dot(offset, offset) > 0.0) {
        ivec2 extent = textureSize(image, 0);
        ivec2 center = ivec2(texcoord * vec2(extent));
        float weightSum = 0.0;
        color = vec4(0.0, 0.0, 0.0, 0.0);
        for (int y = -1; y <= 1; ++y) {
            for (int x = -1; x <= 1; ++x) {
                vec2 delta = vec2(float(x), float(y)) + offset;
                float distance2 = dot(delta, delta);
                if (distance2 < 2.25) {
                    ivec2 pixel = clamp(center + ivec2(x, y), ivec2(0, 0), extent - ivec2(1, 1));
                    vec4 tap = texelFetch(image, pixel, 0);
                    /*
                     * Use YCoCg luminance to bound the influence of an isolated
                     * HDR highlight before it enters the linear accumulation.
                     */
                    float light = max(0.0, dot(tap.rgb, vec3(0.25, 0.5, 0.25)));
                    float weight = exp(-0.5 * distance2 / (2.25 * 0.284 * 0.284)) / (4.0 + light);
                    color += tap * weight;
                    weightSum += weight;
                }
            }
        }
        color /= weightSum;
    } else {
        color = texture(image, texcoord);
    }
    float luma = dot(color.rgb, vec3(0.2126, 0.7152, 0.0722));
    outputColor = vec4(mix(color.rgb, vec3(luma), filters.x), color.a) * filters.y;
}
)glsl";

}  // namespace XOS::Nerion::Detail
#endif
