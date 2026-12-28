/**
 * @file points.h
 * @brief Portable instanced point sprites for the VULKAN scene pass.
 */

#ifndef NXR_ADAPTER_VULKAN_POINTS_H
#define NXR_ADAPTER_VULKAN_POINTS_H

namespace XOS::Nerion::Detail {

/**
 * @brief Expand a compact position and color into a camera-facing strip.
 */
inline constexpr auto vulkanPointVertex = R"glsl(#version 450
layout(location=0) in vec3 position;
layout(location=1) in vec4 tint;
#ifdef NXR_POINT_UV
layout(location=2) in vec2 vertexUv;
#endif
#ifdef NXR_POINT_MORPH
layout(std430,set=3,binding=0) readonly buffer PointDeltas { vec4 deltas[]; };
layout(std430,set=3,binding=1) readonly buffer PointPose { uvec4 entries[]; };
#endif
layout(push_constant) uniform PointControls {
    mat4 pointTransform;
    vec4 pointTint;
    vec4 pointRaster;
    vec4 pointUvX;
    vec4 pointUvY;
};
layout(location=0) out vec2 spriteUv;
layout(location=1) out vec4 color;
layout(location=2) flat out vec4 pointCenter;

void main() {
    vec3 local = position;
    vec4 vertexColor = tint;
    bool colored = (int(pointUvY.w) & 1) != 0;
    #ifdef NXR_POINT_MORPH
    #ifdef NXR_UNIT_POINTS
    uint pointIndex = uint(gl_VertexIndex);
    #else
    uint pointIndex = uint(gl_InstanceIndex);
    #endif
    bool colorMorphed = false;
    for (int i = 0; i < entries.length(); ++i) {
        uvec4 entry = entries[i];
        float weight = uintBitsToFloat(entry.w);
        if (entry.x != 0xffffffffu) {
            local += deltas[entry.x + pointIndex].xyz * weight;
        }
        if (colored && entry.y != 0xffffffffu) {
            vertexColor += deltas[entry.y + pointIndex] * weight;
            colorMorphed = true;
        }
    }
    if (colorMorphed) {
        vertexColor = clamp(vertexColor, 0.0, 1.0);
    }
    #endif
    vec4 center = pointTransform * vec4(local, 1.0);
    // Every pixel of the sprite belongs to the original point, before screen expansion.
    pointCenter = center;
    #ifdef NXR_UNIT_POINTS
    #ifdef NXR_LARGE_POINTS
    gl_PointSize = pointRaster.z > 0.0 && center.w > 0.0
        ? max(1.0, pointRaster.w * (pointRaster.z / center.w))
        : pointRaster.w;
    #else
    gl_PointSize = 1.0;
    #endif
    spriteUv = vec2(0.5);
    #ifdef NXR_POINT_UV
    spriteUv = vertexUv;
    #endif
    color = colored ? pointTint * vertexColor : pointTint;
    gl_Position = center;
    #else
    // Preserve sprites that overlap a viewport edge. Reject centers behind the near or far
    // plane before using their clip W for size attenuation.
    if (!(center.w > 0.0) || center.z < 0.0 || center.z > center.w) {
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
        spriteUv = vec2(0.0);
        color = vec4(0.0);
        return;
    }
    int cornerId = gl_VertexIndex;
    vec2 corner = vec2(cornerId & 1, cornerId >> 1);
    float size = pointRaster.w;
    if (pointRaster.z > 0.0) {
        size *= pointRaster.z / center.w;
    }
    center.xy += (2.0 * corner - 1.0) * pointRaster.xy * max(size, 1.0) * center.w;
    spriteUv = vec2(corner.x, 1.0 - corner.y);
    #ifdef NXR_POINT_UV
    spriteUv = vertexUv;
    #endif
    color = colored ? pointTint * vertexColor : pointTint;
    gl_Position = center;
    #endif
}
)glsl";

/**
 * @brief Apply point-local maps, alpha cutoff and premultiplied blending.
 */
inline constexpr auto vulkanPointFragment = R"glsl(#version 450
layout(push_constant) uniform PointControls {
    mat4 pointTransform;
    vec4 pointTint;
    vec4 pointRaster;
    vec4 pointUvX;
    vec4 pointUvY;
};
#ifdef NXR_POINT_MAPS
layout(set=0,binding=0) uniform sampler2D colorMap;
layout(set=1,binding=0) uniform sampler2D alphaMap;
#endif
layout(location=0) in vec2 spriteUv;
layout(location=1) in vec4 color;
layout(location=2) flat in vec4 pointCenter;
layout(location=0) out vec4 outputColor;

void main() {
    if (NxrCameraClipPosition(pointCenter, sceneRaster.clipping, rasterMaterial.clipping)) {
        discard;
    }
    vec4 result = color;
    if ((int(pointUvY.w) & 64) != 0) {
        vec2 center = (0.5 + vec2(0.5, -0.5) * pointCenter.xy / pointCenter.w) / pointRaster.xy;
        float scale = pointRaster.z > 0.0 ? pointRaster.z / pointCenter.w : 1.0;
        float radius = 0.5 * max(1.0, pointRaster.w * scale);
        float inside = radius - length(gl_FragCoord.xy - center);
        result.a *= clamp(inside / min(0.8, radius * 0.25), 0.0, 1.0);
    }
    #ifdef NXR_POINT_MAPS
    // PointCoord is top-down, like the coordinates interpolated by the quad path.
    vec2 localUv = (int(pointUvY.w) & 32) != 0 ? gl_PointCoord : spriteUv;
    vec3 point = vec3(localUv, 1.0);
    vec2 uv = vec2(dot(point, pointUvX.xyz), dot(point, pointUvY.xyz));
    result *= texture(colorMap, uv);
    result.a *= texture(alphaMap, uv).g;
    #endif
    if (rasterMaterial.coverage.x > 0.0) {
        float alpha = NxrAlphaCoverage(result.a, pointUvX.w);
        if (alpha == 0.0) {
            discard;
        }
        float visibility = NxrFogVisibility(gl_FragCoord, sceneRaster.fog, (int(pointUvY.w) & 16) != 0);
        outputColor = NxrCoverageColor(vec4(result.rgb, alpha), sceneRaster.fog,
                                       visibility, rasterMaterial.coverage.y > 0.0);
        return;
    }
    if (result.a < pointUvX.w) {
        discard;
    }
    float alpha = (int(pointUvY.w) & 2) != 0 ? clamp(result.a, 0.0, 1.0) : 1.0;
    float visibility = NxrFogVisibility(gl_FragCoord, sceneRaster.fog, (int(pointUvY.w) & 16) != 0);
    outputColor = NxrFogged(vec4(result.rgb * alpha, alpha), sceneRaster.fog, visibility);
}
)glsl";

}  // namespace XOS::Nerion::Detail
#endif
