/**
 * @file normal-shaders.h
 * @brief Vulkan color shaders for MeshNormalMaterial without normal or displacement textures.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_NORMAL_SHADERS_H
#define NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_NORMAL_SHADERS_H

namespace XOS::Nerion::Detail {

/**
 * @brief Transform position and normal for a rigid or native instanced normal-material draw.
 * @details Keep world position for the existing fallback when a mesh has no authored normal.
 */
inline constexpr auto vulkanNormalVertex = R"glsl(
layout(location=0) in vec3 position;
layout(location=2) in vec3 normal;
layout(location=1) out vec3 worldPosition;
layout(location=2) out vec3 worldNormal;
layout(push_constant) uniform DrawParameters {
    mat4 transform;
    vec4 tint;
    uvec4 offsets;
} drawParameters;

void main() {
    vec3 p = position;
    vec3 n = normal;
#ifdef NXR_RENDER_MESH_INSTANCES
    const uint start = NxrInstanceStart(drawParameters.offsets, uint(gl_InstanceIndex));
    vec3 ignoredTangent = vec3(0.0);
    vec4 ignoredColor = vec4(1.0);
    NxrInstanceMorph(start, uint(gl_VertexIndex), drawParameters.offsets.w,
                     p, n, ignoredTangent, ignoredColor);
    const mat4 transform = NxrInstanceClip(start, drawParameters.offsets);
    const mat4 model = NxrInstanceModel(start, drawParameters.offsets.w);
    const mat4 normalMatrix = NxrInstanceNormal(start, drawParameters.offsets.w);
    gl_Position = transform * vec4(p, 1.0);
#else
    gl_Position = drawParameters.transform * vec4(p, 1.0);
#endif
    worldPosition = (model * vec4(p, 1.0)).xyz;
    const vec3 world = mat3(normalMatrix) * n;
    worldNormal = world * inversesqrt(max(dot(world, world), 1e-20));
}
)glsl";

/**
 * @brief Encode the same view-space normal, opacity, and clipping as forward shading.
 */
inline constexpr auto vulkanNormalFragment = R"glsl(
layout(location=1) in vec3 worldPosition;
layout(location=2) in vec3 worldNormal;
layout(location=0) out vec4 outputColor;
layout(std140,set=2,binding=1) uniform Lights { Lighting lighting; };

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
    bool flatNormal = (int(material[5].w) & 131072) != 0;
    vec3 normal;
    if (!flatNormal && dot(worldNormal, worldNormal) > 1e-20) {
        normal = NxrUnitNormal(worldNormal) * (gl_FrontFacing ? 1.0 : -1.0);
    } else {
        // Vulkan's framebuffer Y convention matches the forward shader's negated derivative.
        normal = NxrUnitNormal(cross(dFdx(worldPosition), -dFdy(worldPosition)));
    }
    vec3 encoded = NxrUnitNormal((lighting.worldToView * vec4(normal, 0.0)).xyz) * 0.5 + 0.5;
    float opacity = material[7].w;
    float alpha = alphaToCoverage ? opacity * clipCoverage : opacity;
    float rgbScale = alphaToCoverage && rasterMaterial.coverage.y <= 0.0 ? 1.0 : alpha;
    outputColor = vec4(encoded * rgbScale, alpha);
}
)glsl";

}  // namespace XOS::Nerion::Detail
#endif
