/**
 * @file points.h
 * @brief Portable instanced point sprites for the GLES scene pass.
 */

#ifndef NXR_ADAPTER_GLES_POINTS_H
#define NXR_ADAPTER_GLES_POINTS_H

namespace XOS::Nerion::Detail {

/**
 * @brief Expand a compact position and color into a camera-facing strip.
 */
inline constexpr auto glesPointVertex = R"glsl(#version 300 es
precision highp float;
precision highp int;
layout(location=0) in vec3 position;
layout(location=1) in vec4 tint;
#ifdef NXR_POINT_UV
layout(location=2) in vec2 vertexUv;
#endif
uniform mat4 pointTransform;
uniform vec4 pointTint;
uniform vec4 pointRaster;
uniform vec4 pointUvX;
uniform vec4 pointUvY;
#if defined(NXR_POINT_MORPH) && !defined(NXR_UNIT_POINTS)
uniform int pointFirst;
#endif
out vec2 spriteUv;
out vec4 color;
flat out vec4 pointCenter;

void main() {
    vec3 local = position;
    vec4 vertexColor = tint;
    bool colored = (int(pointUvY.w) & 1) != 0;
    #ifdef NXR_POINT_MORPH
    #ifdef NXR_UNIT_POINTS
    uint pointIndex = uint(gl_VertexID);
    #else
    uint pointIndex = uint(pointFirst) + uint(gl_InstanceID);
    #endif
    uint width = uint(textureSize(morphDeltas, 0).x);
    bool colorMorphed = false;
    for (int i = 0; i < morphCount; ++i) {
        uvec4 entry = morphEntries[i];
        float weight = uintBitsToFloat(entry.w);
        local += NxrMorphDelta(entry.x, width, pointIndex).xyz * weight;
        if (colored && entry.y != 0xffffffffu) {
            vertexColor += NxrMorphDelta(entry.y, width, pointIndex) * weight;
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
    gl_PointSize = pointRaster.z > 0.0 && center.w > 0.0
        ? max(1.0, pointRaster.w * (pointRaster.z / center.w))
        : pointRaster.w;
    spriteUv = vec2(0.5);
    #ifdef NXR_POINT_UV
    spriteUv = vertexUv;
    #endif
    color = colored ? pointTint * vertexColor : pointTint;
    center.z = 2.0 * center.z - center.w;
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
    int cornerId = gl_VertexID;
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
    center.z = 2.0 * center.z - center.w;
    gl_Position = center;
    #endif
}
)glsl";

/**
 * @brief Apply point-local maps, alpha cutoff and premultiplied blending.
 */
inline constexpr auto glesPointFragment = R"glsl(#version 300 es
precision highp float;
precision highp int;
uniform mat4 pointTransform;
uniform vec4 pointTint;
uniform vec4 pointRaster;
uniform vec4 pointUvX;
uniform vec4 pointUvY;
#define NXR_POINT_MAPS
uniform sampler2D colorMap;
uniform sampler2D alphaMap;
in vec2 spriteUv;
in vec4 color;
flat in vec4 pointCenter;
layout(location=0) out vec4 outputColor;

void main() {
    if (NxrCameraClipPosition(pointCenter, sceneRaster.clipping, rasterMaterial.clipping)) {
        discard;
    }
    vec4 result = color;
    if ((int(pointUvY.w) & 64) != 0) {
        vec2 center = (0.5 + vec2(0.5) * pointCenter.xy / pointCenter.w) / pointRaster.xy;
        float scale = pointRaster.z > 0.0 ? pointRaster.z / pointCenter.w : 1.0;
        float radius = 0.5 * max(1.0, pointRaster.w * scale);
        float inside = radius - length(gl_FragCoord.xy - center);
        result.a *= clamp(inside / min(0.8, radius * 0.25), 0.0, 1.0);
    }
    #ifdef NXR_POINT_MAPS
    if ((int(pointUvY.w) & 4) != 0) {
        // PointCoord is top-down, matching the UVs from the quad expansion.
        vec2 localUv = (int(pointUvY.w) & 32) != 0 ? gl_PointCoord : spriteUv;
        vec3 point = vec3(localUv, 1.0);
        vec2 uv = vec2(dot(point, pointUvX.xyz), dot(point, pointUvY.xyz));
        result *= texture(colorMap, uv);
        result.a *= texture(alphaMap, uv).g;
    }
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
