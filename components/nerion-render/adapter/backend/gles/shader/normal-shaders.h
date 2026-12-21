/**
 * @file normal-shaders.h
 * @brief GLES color shaders for normal materials without normal, bump or displacement maps.
 */

#ifndef NXR_RENDER_ADAPTER_GLES_SHADER_NORMAL_SHADERS_H
#define NXR_RENDER_ADAPTER_GLES_SHADER_NORMAL_SHADERS_H

#include "fog-shading.h"
#include "scene-lighting-type.h"
#include "scene-raster-shading.h"
#include "deformation-shader.h"
#include "mesh-instances.h"
#include "../../../scene-lighting.h"
#include "../../../scene-raster-uniforms.h"

#include <string>

namespace XOS::Nerion::Detail {

/**
 * @brief Pass only the world position and normal needed to encode the material's color.
 * @param instanceCapacity Uniform-block instance capacity, or zero for an individual draw.
 * @param instanceTexture Whether the instanced shader uses a texture rather than a uniform block.
 * @return Vertex source in GLSL ES 3.0.
 */
inline std::string GlesNormalVertex(unsigned instanceCapacity, bool instanceTexture) {
    std::string source = "#version 300 es\nprecision highp int;\n";
    if (instanceCapacity || instanceTexture) {
        source += GlesDeformationSource() + GlesMeshInstances(instanceCapacity, instanceTexture);
    }
    return source + R"glsl(
layout(location=0) in vec3 position;
layout(location=2) in vec3 normal;
uniform mat4 transform;
uniform mat4 model;
uniform mat4 normalMatrix;
out vec3 worldPosition;
out vec3 worldNormal;

void main() {
    vec3 p = position;
    vec3 n = normal;
#ifdef NXR_RENDER_MESH_INSTANCES
    NxrRasterInstance instance = NxrLoadInstance(gl_InstanceID, true);
    vec3 ignoredTangent = vec3(0.0);
    vec4 ignoredColor = vec4(1.0);
    uvec2 morph = floatBitsToUint(instance.normal[3].xy);
    NxrApplyMorphRange(morph.x, morph.y, p, n, ignoredTangent, ignoredColor);
    mat4 transform = NxrInstanceClip(instance.transform);
    mat4 model = instance.model;
    mat4 normalMatrix = instance.normal;
#endif
    vec4 local = vec4(p, 1.0);
    gl_Position = transform * local;
    gl_Position.z = 2.0 * gl_Position.z - gl_Position.w;
    worldPosition = (model * local).xyz;
    vec3 world = mat3(normalMatrix) * n;
    worldNormal = world * inversesqrt(max(dot(world, world), 1e-20));
}
)glsl";
}

/**
 * @brief Preserve clipping, opacity and face orientation while encoding view-space normals.
 * @return Untextured normal-material fragment source in GLSL ES 3.0.
 */
inline std::string GlesNormalFragment() {
    std::string source = R"glsl(#version 300 es
precision highp float;
precision highp int;
#define float4 vec4
#define float4x4 mat4
#define NXR_RENDER_FOG_BOTTOM_UP
)glsl";
    source += "#define NXR_RENDER_MAX_LIGHTS " + std::to_string(SceneLighting::capacity_) + '\n';
    source.append(kGlesFogShading).append(kGlesSceneRasterShading).append(kGlesLitLightingType);
    return source + R"glsl(
layout(std140) uniform RasterMaterialBlock { NxrRasterMaterial rasterMaterial; };
layout(std140) uniform SceneLighting { Lighting lighting; };
uniform vec2 normalControls;
in vec3 worldPosition;
in vec3 worldNormal;
layout(location=0) out vec4 outputColor;

vec3 NxrUnitNormal(vec3 value) {
    return value * inversesqrt(max(dot(value, value), 1e-20));
}

void main() {
    bool alphaToCoverage = rasterMaterial.coverage.x > 0.0;
    float clipCoverage = NxrCameraCoverage(
        gl_FragCoord, lighting.raster.clipping, rasterMaterial.clipping, alphaToCoverage);
    if (clipCoverage == 0.0) {
        discard;
    }
    vec3 normal;
    if (normalControls.y == 0.0 && dot(worldNormal, worldNormal) > 1e-20) {
        normal = NxrUnitNormal(worldNormal) * (gl_FrontFacing ? 1.0 : -1.0);
    } else {
        // GLES uses an upward framebuffer derivative, unlike the Vulkan and Metal shaders.
        normal = NxrUnitNormal(cross(dFdx(worldPosition), dFdy(worldPosition)));
    }
    vec3 encoded = NxrUnitNormal((lighting.worldToView * vec4(normal, 0.0)).xyz) * 0.5 + 0.5;
    float opacity = normalControls.x;
    float alpha = alphaToCoverage ? opacity * clipCoverage : opacity;
    float rgbScale = alphaToCoverage && rasterMaterial.coverage.y <= 0.0 ? 1.0 : alpha;
    outputColor = vec4(encoded * rgbScale, alpha);
}
)glsl";
}

}  // namespace XOS::Nerion::Detail
#endif
