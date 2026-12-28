/**
 * @file lit-shaders.h
 * @brief Binds the lighting implementation to GLES 3.0 shader entry points.
 */

#ifndef NXR_RENDER_ADAPTER_GLES_LIT_SHADERS_H
#define NXR_RENDER_ADAPTER_GLES_LIT_SHADERS_H

#include "aces-shading.h"
#include "basic-cube-shading.h"
#include "depth-material-shading.h"
#include "environment-box-shading.h"
#include "environment-radiance-kernel.h"
#include "environment-shadow-shading.h"
#include "fog-shading.h"
#include "matcap-shading.h"
#include "neutral-shading.h"
#include "pbr-shading.h"
#include "postprocess/screen-response-kernel.h"
#include "punctual-light-shading.h"
#include "rect-area-shading.h"
#include "scene-lighting-type.h"
#include "scene-raster-shading.h"
#include "shadow-material-shading.h"
#include "sprite-shading.h"
#include "texture-uv-kernel.h"
#include "toon-shading.h"
#include "transmission-shading.h"
#include "lit-shading.h"
#include "closure-occlusion.h"
#include "closure-program.h"
#include "closure-raycast.h"
#include "deformation-shader.h"
#include "mesh-instances.h"
#include "shadow-shading.h"
#include "../../../scene-lighting.h"
#include "../../../shadow-uniforms.h"

#include <string>

namespace XOS::Nerion::Detail {

/**
 * @brief Transform the mesh position and surface frame into clip and world coordinates.
 * @param instanceCapacity Native instance block capacity, or zero for individual draws.
 * @param instanceTexture Whether to use a texture-backed instance stream.
 */
inline std::string GlesLitVertex(unsigned instanceCapacity = 0, bool instanceTexture = false) {
    return "#version 300 es\n" + GlesDeformationSource() +
           GlesMeshInstances(instanceCapacity, instanceTexture) + "#define NXR_RENDER_MAX_LIGHTS " +
           std::to_string(SceneLighting::capacity_) + "\n" +
           "#define float3 vec3\n#define float4 vec4\n#define float4x4 mat4\n"
           "#define NXR_RENDER_RASTER_TYPES_ONLY\n" +
           kGlesFogShading + kGlesSceneRasterShading + kGlesLitLightingType +
           kGlesBasicCubeShading + kGlesTextureUv + R"glsl(
layout(std140) uniform SceneLighting { Lighting lighting; };
layout(location=0) in vec3 position;
layout(location=1) in vec2 uv;
layout(location=2) in vec3 normal;
layout(location=3) in vec4 tangent;
layout(location=6) in vec2 uv1;
layout(location=7) in vec2 uv2;
layout(location=8) in vec2 uv3;
layout(location=9) in vec4 vertexColor;
uniform mat4 transform;
uniform mat4 model;
uniform mat4 normalMatrix;
uniform vec4 material[76];
uniform highp sampler2D displacementMap;
out vec2 texcoord;
out vec4 uv01;
out vec4 uv23;
out vec3 worldPosition;
out vec3 worldNormal;
out vec4 worldTangent;
out vec3 worldBitangent;
out highp vec3 generatedAxis;
out highp vec3 graphTangent;
out highp vec2 cornerWeights;
out highp vec4 layerColor;
out vec4 interpolatedColor;
out vec2 clipDepth;
out vec3 hashPosition;
void main() {
    hashPosition = position;
    vec3 displaced = position;
    vec3 localNormal = normal;
    vec3 localTangent = tangent.xyz;
#ifdef NXR_RENDER_MESH_INSTANCES
    NxrRasterInstance instance = NxrLoadInstance(gl_InstanceID, true);
    mat4 transform = NxrInstanceClip(instance.transform);
    mat4 model = instance.model;
    mat4 normalMatrix = instance.normal;
    interpolatedColor = vertexColor;
    uvec2 morph = floatBitsToUint(instance.normal[3].xy);
    NxrApplyMorphRange(morph.x, morph.y, displaced, localNormal, localTangent, interpolatedColor);
    layerColor = interpolatedColor;
    interpolatedColor = material[22].w > 0.0 ? instance.tint : layerColor * instance.tint;
#else
    interpolatedColor = vertexColor;
    NxrApplyMorph(displaced, localNormal, localTangent, interpolatedColor);
    layerColor = interpolatedColor;
    if (material[22].w > 0.0) interpolatedColor = vec4(1.0);
    if (skinned) {
        mat4 skin = NxrSkinMatrix();
        displaced = (skin * vec4(displaced, 1.0)).xyz;
        localNormal = mat3(skin) * localNormal;
        localTangent = mat3(skin) * localTangent;
    }
#endif
    bool secondary = material[12].w > 0.0;
    uv01 = vec4(uv, secondary ? uv1 : vec2(0.0));
    uv23 = secondary ? vec4(uv2, uv3) : vec4(0.0);
    if (material[4].w > 0.0 && dot(localNormal, localNormal) > 0.0) {
        vec2 displacementUv = NxrTextureUv(uv01, uv23, material[21], material[22]);
        float height = textureLod(displacementMap, displacementUv, 0.0).r * material[4].y + material[4].z;
        displaced += height * normalize(localNormal);
    }
    gl_Position = transform * vec4(displaced, 1.0);
    clipDepth = gl_Position.zw;
    gl_Position.z = 2.0 * gl_Position.z - gl_Position.w;
    texcoord = NxrTextureUv(uv01, uv23, material[11], material[12]);
    worldPosition = (model * vec4(displaced, 1.0)).xyz;
    highp vec2 radial = (position.xy - vec2(material[14].w, material[16].w)) *
                        vec2(material[18].w, material[20].w);
    generatedAxis = mat3(model) * vec3(-radial.y, radial.x, 0.0);
    int corner = gl_VertexID % 3;
    cornerWeights = vec2(float(corner == 0),float(corner == 1));
    vec3 transformedNormal = mat3(normalMatrix) * localNormal;
    worldNormal = transformedNormal * inversesqrt(max(dot(transformedNormal, transformedNormal), 1e-20));
    worldTangent = vec4(mat3(model) * localTangent, tangent.w * normalMatrix[3][3]);
    graphTangent = mat3(normalMatrix) * localTangent;
    graphTangent *= inversesqrt(max(dot(graphTangent,graphTangent),1e-20));
    worldBitangent = vec3(0.0);
    if (material[8].w > 0.0 && abs(worldTangent.w) > 0.5) {
        // Resolve each axis at the vertices before interpolating the glTF tangent frame.
        vec3 tAxis = worldTangent.xyz * inversesqrt(max(dot(worldTangent.xyz, worldTangent.xyz), 1e-20));
        vec3 bAxis = cross(worldNormal, tAxis);
        worldTangent.xyz = tAxis;
        worldBitangent = bAxis * (worldTangent.w * inversesqrt(max(dot(bAxis, bAxis), 1e-20)));
    }
    // Only Basic's cube branch reads the ray. The normal remains available to view guides.
    if (NxrBasicCubeEnabled(material[5].y, material[10])) {
        vec4 eye = lighting.eyeDirection.w > 0.0
            ? vec4(-lighting.eyeDirection.xyz, 0.0) : vec4(lighting.camera.xyz, 1.0);
        vec3 incident = NxrBasicCubeIncident(worldPosition, eye);
        worldTangent.xyz = NxrBasicCubeRay(incident, worldNormal, material[10]);
        if ((int(material[10].w) & 9) == 9) {
            worldBitangent = refract(incident, -worldNormal, material[10].y);
        }
    }
}
)glsl";
}

/**
 * @brief Assemble a GLES fragment shader with C++-matched uniform layout and samplers.
 * @param pbrOnly Whether every draw using the program has a physical material.
 * @param classicOnly Whether every draw using the program has a nonphysical material.
 * @param clearcoat Whether to compile the extra clearcoat lobe and its maps.
 * @param substrateEffects Whether optional lobes below clearcoat may contribute.
 * @param transmission Whether the material samples the opaque backdrop.
 * @param shadowSampling Whether the program can sample the View's shadow atlas.
 * @param environmentShadows Whether the packed light list includes distant HDR sources.
 * @param ambientGuides Whether to write the opaque normal and ambient radiance targets.
 * @return GLSL ES source with the selected sampler interface.
 */
inline std::string GlesLitFragment(
    bool pbrOnly,
    bool classicOnly,
    bool clearcoat,
    bool substrateEffects,
    bool transmission,
    bool shadowSampling,
    bool ambientGuides,
    bool environmentShadows) {
    // GLSL spellings of the shader operations shared with Metal.
    std::string source = "#version 300 es\n#extension GL_EXT_texture_query_lod : enable\n";
    if (clearcoat) {
        source += "#define NXR_RENDER_CLEARCOAT\n";
    }
    if (ambientGuides) {
        source += "#define NXR_RENDER_AMBIENT_GUIDES\n";
    }
    source +=
        pbrOnly ? "#define NXR_RENDER_PBR_ONLY true\n" : "#define NXR_RENDER_PBR_ONLY false\n";
    source += classicOnly ? "#define NXR_RENDER_CLASSIC_ONLY true\n"
                          : "#define NXR_RENDER_CLASSIC_ONLY false\n";
    source += substrateEffects ? "#define NXR_RENDER_SUBSTRATE_EFFECTS true\n"
                               : "#define NXR_RENDER_SUBSTRATE_EFFECTS false\n";
    source += transmission ? "#define NXR_RENDER_MAY_TRANSMIT true\n"
                           : "#define NXR_RENDER_MAY_TRANSMIT false\n";
    // The uniform keeps shadow-only materials and fallback programs on the same binding contract.
    source += shadowSampling ? "#define NXR_RENDER_RECEIVE_SHADOWS (material[5].y > 0.0)\n"
                             : "#define NXR_RENDER_RECEIVE_SHADOWS false\n";
    source += R"glsl(precision highp float;
precision highp int;
precision highp sampler2D;
precision highp sampler2DShadow;
#define float2 vec2
#define float3 vec3
#define float4 vec4
#define float3x3 mat3
#define float4x4 mat4
#define int2 ivec2
#define NXR_RENDER_CONSTANT const
#define NXR_RENDER_AREA_BINDING(slot) layout(std140)
#define NXR_RENDER_AREA_PARAMETERS
#define NXR_RENDER_AREA_ARGUMENTS
#define NXR_RENDER_AREA_VIEW
#define NXR_RENDER_AREA_ACCUMULATOR inout float3
#define NXR_RENDER_DX dFdx
#define NXR_RENDER_DY dFdy
#define rsqrt inversesqrt
#define NXR_RENDER_SAMPLE(map,coord) texture(map,coord)
#define NXR_RENDER_DATA_PARAMETERS
#define NXR_RENDER_DATA_ARGUMENTS
#define NXR_RENDER_DATA_NATIVE(uv) NXR_RENDER_SAMPLE(dfgMap,uv)
#define NXR_RENDER_DATA_NATIVE_LOD(uv,lod) textureLod(dfgMap,uv,lod)
#define NXR_RENDER_DATA_READ(pixel) texelFetch(dfgMap,pixel,0)
#ifdef GL_EXT_texture_query_lod
#define NXR_RENDER_DATA_LOD(uv,extent) textureQueryLOD(dfgMap, (uv) * vec2(extent) / vec2(textureSize(dfgMap, 0))).y
#endif
#define NXR_RENDER_SAMPLE_DATA(slot,uv) NxrDataSample(NXR_RENDER_DATA_ARGUMENTS uv, material[53+(slot)], int(material[60].x), int(material[60+((slot)+1)/4][((slot)+1)%4]))
#define NXR_RENDER_DFG(uv) NxrDfgLookup(uv, NXR_RENDER_SUBSTRATE_EFFECTS && material[60].x >= 0.0)
#define NXR_RENDER_MAP_UV(slot) NxrTextureUv(uv01, uv23, material[11+2*(slot)], material[12+2*(slot)])
#define NXR_RENDER_ALPHA_UV NxrTextureUv(uv01, uv23, material[62], material[63])
#define NXR_RENDER_TRANSFORM_NORMAL(value) (mat3(normalMatrix) * (value))
#define NXR_RENDER_DISCARD() discard
#ifdef NXR_RENDER_AMBIENT_GUIDES
#define NXR_RENDER_OUTPUT(color) outputColor = color; guideNormal = vec4(normal, (materialMaps & 262144) != 0 ? -roughness : roughness); guideResponse = NxrPackScreenResponse(ambientDiffuse * coatTransmittance, diffuseResponse, specularResponse)
#else
#define NXR_RENDER_OUTPUT(color) outputColor = color
#endif
#define NXR_RENDER_ALPHA_TEST true
#define NXR_RENDER_BACKDROP_SIZE(lod) vec2(textureSize(backdropMap,int(lod)))
#define NXR_RENDER_BACKDROP_SAMPLE(uv,lod) textureLod(backdropMap,uv,lod)
#define NXR_RENDER_BACKDROP_COMBINE_DIVISIONS
#define NXR_RENDER_BACKDROP_PARAMETERS
#define NXR_RENDER_BACKDROP_ARGUMENTS
#define NXR_RENDER_SHADOW_DISK(a,b,c,d,e) float2[5](a,b,c,d,e)
#define NXR_RENDER_SHADOW_PARAMETERS
#define NXR_RENDER_SHADOW_ARGUMENTS
#define NXR_RENDER_SHADOW_UV_Y(y) ((y) * 0.5 + 0.5)
#define NXR_RENDER_SHADOW_OFFSET_Y(y) (y)
#ifdef NXR_RENDER_CLEARCOAT
#define NXR_RENDER_SHADOW_COMPARE(uv,depth) NxrGlesShadowCompare(uv,depth)
#else
#define NXR_RENDER_SHADOW_COMPARE(uv,depth) texture(shadowMap, vec3(uv,depth))
#endif
#define NXR_RENDER_SHADOW_READ(uv) textureLod(shadowDepthMap, uv, 0.0).r
#define NXR_RENDER_SHADOW_PIXEL gl_FragCoord.xy
)glsl";
    source += "#define NXR_RENDER_MAX_LIGHTS " + std::to_string(SceneLighting::capacity_) + '\n';
    source += "#define NXR_RENDER_SHADOW_FACES " + std::to_string(ShadowUniforms::capacity_) + '\n';
    source.append("#define NXR_RENDER_FOG_BOTTOM_UP\n")
        .append("#define NXR_RENDER_MULTISAMPLE_SRGB\n")
        .append(kGlesNeutralShading)
        .append(kGlesAcesShading)
        .append(kGlesFogShading)
        .append(kGlesSceneRasterShading)
        .append(
            "layout(std140) uniform RasterMaterialBlock { NxrRasterMaterial rasterMaterial; };\n")
        .append(kGlesLitLightingType)
        .append(kGlesShadowLightingType)
        .append(R"glsl(
layout(std140) uniform SceneLighting { Lighting lighting; };
layout(std140) uniform DfgTable { uvec4 dfgTable[960]; };
layout(std140) uniform ShadowBlock { ShadowData shadowData; };
uniform vec4 material[76];
uniform mat4 normalMatrix;
uniform sampler2D baseMap, propertyMap, surfaceMap, emissiveMap, aoMap, dfgMap, environmentMap;
uniform sampler2D transmissionMap, thicknessMap, backdropMap;
uniform sampler2D specularIntensityMap, specularColorMap;
uniform sampler2D shadowDepthMap;
#ifdef NXR_RENDER_CLEARCOAT
uniform sampler2D clearcoatMap, clearcoatRoughnessMap, clearcoatNormalMap;

float NxrGlesShadowCompare(vec2 uv, float depth) {
    // Use the raw atlas for both blocker search and comparison so the coated variant stays
    // within the GLES 3 fragment sampler minimum. Compare before bilinear interpolation.
    ivec2 lastPixel = textureSize(shadowDepthMap, 0) - 1;
    vec2 pixel = uv * vec2(lastPixel + 1) - 0.5;
    ivec2 first = ivec2(floor(pixel));
    ivec2 low = clamp(first, ivec2(0), lastPixel);
    ivec2 high = clamp(first + 1, ivec2(0), lastPixel);
    vec2 weight = fract(pixel);
    vec4 samples = vec4(
        texelFetch(shadowDepthMap, low, 0).r,
        texelFetch(shadowDepthMap, ivec2(high.x, low.y), 0).r,
        texelFetch(shadowDepthMap, ivec2(low.x, high.y), 0).r,
        texelFetch(shadowDepthMap, high, 0).r);
    vec4 visible = step(vec4(depth), samples);
    return mix(mix(visible.x, visible.y, weight.x), mix(visible.z, visible.w, weight.x), weight.y);
}
#else
uniform sampler2DShadow shadowMap;
#endif
in vec2 texcoord;
in vec4 uv01;
in vec4 uv23;
in vec3 worldPosition;
in vec3 worldNormal;
in vec4 worldTangent;
in vec3 worldBitangent;
in highp vec3 generatedAxis;
in highp vec3 graphTangent;
in highp vec2 cornerWeights;
in highp vec4 layerColor;
in vec4 interpolatedColor;
in vec2 clipDepth;
in vec3 hashPosition;
layout(location=0) out vec4 outputColor;
#ifdef NXR_RENDER_AMBIENT_GUIDES
layout(location=1) out vec4 guideNormal;
layout(location=2) out uvec4 guideResponse;
#endif
)glsl")
        .append(kGlesTextureUv)
        .append(kGlesLitNormalFunctions)
        .append(kGlesClosureImages)
        .append(kGlesClosureOcclusion)
        .append(kGlesClosureRaycast)
        .append(kGlesClosureProgram)
        .append(kGlesMaterialDataSampling)
        .append(kGlesPbrShadingFunctions)
        .append(kGlesLitDfgSampling)
        .append(kGlesPbrEnvironmentAlbedo)
        .append(kGlesTransmissionShadingFunctions)
        .append(kGlesMatcapShading)
        .append(kGlesToonShading)
        .append(kGlesPunctualLightShading)
        .append(kGlesRectAreaTables)
        .append(kGlesRectAreaShading)
        .append(kGlesEnvironmentRadiance)
        .append(kGlesBasicCubeShading)
        .append(kGlesEnvironmentBoxShading)
        .append(kGlesScreenResponse)
        .append(kGlesShadowLightingFunctions)
        .append(kGlesRectAreaContribution)
        .append(environmentShadows ? "#define NXR_RENDER_ENVIRONMENT_SHADOWS 1\n" : "")
        .append(environmentShadows ? kGlesEnvironmentShadowShading : "")
        .append(kGlesShadowMaterialShading)
        .append(kGlesDepthMaterialShading)
        .append(kGlesSpriteShading)
        .append(R"glsl(
void NxrDiscardHardClip(vec4 position, NxrRasterClipping clipping) {
    int count = int(clipping.viewport.z);
    int intersection = int(clipping.viewport.w);
    bool outsideIntersection = count > intersection;
    // ANGLE's Desktop OpenGL path can lose a discard driven by dynamically indexed
    // clipping planes in the full surface shader. Keep every plane access constant.
#define NXR_RENDER_TEST_PLANE(i) \
    if (i < count) { \
        float distance = dot(clipping.planes[i], position); \
        if (i < intersection && distance < 0.0) { discard; } \
        if (i >= intersection && distance >= 0.0) { outsideIntersection = false; } \
    }
    NXR_RENDER_TEST_PLANE(0)
    NXR_RENDER_TEST_PLANE(1)
    NXR_RENDER_TEST_PLANE(2)
    NXR_RENDER_TEST_PLANE(3)
    NXR_RENDER_TEST_PLANE(4)
    NXR_RENDER_TEST_PLANE(5)
    NXR_RENDER_TEST_PLANE(6)
    NXR_RENDER_TEST_PLANE(7)
#undef NXR_RENDER_TEST_PLANE
    if (outsideIntersection) {
        discard;
    }
}

void main() {
    edgeDX = dFdx(cornerWeights);
    edgeDY = dFdy(cornerWeights);
    edgePX = dFdx(worldPosition);
    edgePY = dFdy(worldPosition);
    vec2 uv = texcoord;
    float face = gl_FrontFacing ? 1.0 : -1.0;
    bool alphaToCoverage = rasterMaterial.coverage.x > 0.0;
    float clipCoverage = 1.0;
    if (alphaToCoverage) {
        clipCoverage = NxrCameraCoverage(
            gl_FragCoord, lighting.raster.clipping, rasterMaterial.clipping, true);
        if (clipCoverage == 0.0) {
            discard;
        }
    } else if (lighting.raster.clipping.viewport.z != 0.0 ||
               rasterMaterial.clipping.viewport.z != 0.0) {
        vec4 position = NxrClipFromRaster(gl_FragCoord, lighting.raster.clipping);
        NxrDiscardHardClip(position, lighting.raster.clipping);
        // Local equations use the undisplaced camera sample and undo its clip-space jitter.
        position.xy -= position.w * lighting.raster.clipping.rasterOffset.zw;
        NxrDiscardHardClip(position, rasterMaterial.clipping);
    }
)glsl");
    return source.append(kGlesLitShadingBody).append("}\n");
}

/**
 * @brief Assemble the radiance-only fragment program for the scene background.
 * @param ambientGuides Whether the framebuffer includes surface response attachments.
 * @return GLSL ES source using the same material lanes and radiance sampler as forward shading.
 */
inline std::string GlesSkyFragment(bool ambientGuides) {
    std::string source = "#version 300 es\n";
    if (ambientGuides) {
        source += "#define NXR_RENDER_AMBIENT_GUIDES\n";
    }
    source += "#define NXR_RENDER_MAX_LIGHTS " + std::to_string(SceneLighting::capacity_) + '\n';
    return source
        .append(R"glsl(
precision highp float;
precision highp int;
precision highp sampler2D;
#define float2 vec2
#define float3 vec3
#define float4 vec4
#define float4x4 mat4
#define float3x3 mat3
#define NXR_RENDER_RASTER_TYPES_ONLY
#define NXR_RENDER_MULTISAMPLE_SRGB
)glsl")
        .append(kGlesNeutralShading)
        .append(kGlesAcesShading)
        .append(kGlesFogShading)
        .append(kGlesSceneRasterShading)
        .append(kGlesLitLightingType)
        .append(kGlesEnvironmentRadiance)
        .append(R"glsl(
layout(std140) uniform SceneLighting { Lighting lighting; };
uniform vec4 material[76];
uniform sampler2D environmentMap;
in vec3 worldPosition;
layout(location=0) out vec4 outputColor;
#ifdef NXR_RENDER_AMBIENT_GUIDES
layout(location=1) out vec4 guideNormal;
layout(location=2) out uvec4 guideResponse;
#endif

void main() {
    NxrRadianceLayout atlas = NxrRadianceAtlas(environmentMap, material[10].w < 0.0);
    vec4 rotation = vec4(material[10].yz, material[9].zw);
    float mode = material[9].y;
    float bandPosition = mode * (2.0 - mode) * atlas.lastBand;
    if (mode < 0.0) {
        /*
         * Differentiate the continuous cube surface before unfolding faces into tiles.
         * Adjacent pixels straddling a seam must not select the coarsest sky level.
         */
        vec3 direction = NxrEnvironmentRay(worldPosition, rotation);
        vec3 axis = abs(direction);
        vec3 surface = direction * (0.5 * atlas.base / max(max(axis.x, axis.y), max(axis.z, 1e-8)));
        vec3 dx = dFdx(surface);
        vec3 dy = dFdy(surface);
        atlas.lastBand = -mode;
        float area = max(dot(dx, dx), dot(dy, dy));
        bandPosition = min(0.5 * log2(max(1.0, area)), atlas.lastBand);
    }
    vec3 sky = NxrEnvironmentBands(environmentMap, worldPosition, bandPosition, rotation, atlas);
    outputColor = NxrFogged(vec4(sky * material[10].x, 1.0), lighting.raster.fog, 1.0);
#ifdef NXR_RENDER_AMBIENT_GUIDES
    // A sky pixel has a color but no surface to light.
    guideNormal = vec4(0.0, 0.0, 0.0, 1.0);
    guideResponse = uvec4(0u);
#endif
}
)glsl");
}

/**
 * @brief Depth-only fragment entry for opaque casters.
 */
inline constexpr auto glesShadowDepth = R"glsl(#version 300 es
void main() {
}
)glsl";

/**
 * @brief Depth-only fragment entry for an opaque caster with material clipping.
 */
inline constexpr auto glesShadowClip = R"glsl(#version 300 es
precision highp float;
void main() {
    if (NxrSceneClipped(gl_FragCoord, rasterMaterial.clipping)) {
        discard;
    }
}
)glsl";

/**
 * @brief Assemble the depth fragment that applies the color material's cutout coverage.
 * @return Shader source with the same UV selection function as the forward shader.
 */
inline std::string GlesShadowMask() {
    return std::string{R"glsl(#version 300 es
precision highp float;
)glsl"} + kGlesTextureUv +
           R"glsl(
uniform vec4 coverage;
uniform highp sampler2D baseMap;
uniform highp sampler2D alphaMap;
uniform vec4 alphaUv[2];
in vec2 texcoord;
in vec4 uv01;
in vec4 uv23;
in vec4 interpolatedColor;
void main() {
    if (NxrSceneClipped(gl_FragCoord, rasterMaterial.clipping)) {
        discard;
    }
    float alpha = texture(baseMap, texcoord).a * interpolatedColor.a * coverage.x;
    if (coverage.z > 0.0) {
        alpha *= texture(alphaMap, NxrTextureUv(uv01, uv23, alphaUv[0], alphaUv[1])).g;
    }
    if (alpha < coverage.y) {
        discard;
    }
}
)glsl";
}

}  // namespace XOS::Nerion::Detail
#endif
