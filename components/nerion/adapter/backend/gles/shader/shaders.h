/**
 * @file shaders.h
 * @brief Embeds GLES shaders for meshes, instanced rectangles, and composition.
 */

#ifndef NXR_ADAPTER_GLES_SHADERS_H
#define NXR_ADAPTER_GLES_SHADERS_H

#include "deformation-shader.h"
#include "mesh-instances.h"
#include "../../../fog-shading.h"
#include "../../../glsl-texture-uv.h"

#include <string>
#include <string_view>

namespace XOS::Nerion::Detail {

/**
 * @brief Provide the SceneLighting prefix to an unlit fragment stage.
 * @param source GLSL declaring high precision before its uniforms and entry point.
 * @return Source sharing the fog buffer bound by the scene pass.
 */
inline std::string GlesFogFragment(std::string source) {
    constexpr std::string_view precision = "precision highp float;\n";
    const auto offset = source.find(precision) + precision.size();
    source.insert(offset, std::string{"#define float4 vec4\n#define NXR_FOG_BOTTOM_UP\n"} +
        fogShading + "layout(std140) uniform FogBlock { NxrFogData sceneFog; };\n");
    return source;
}

/**
 * @brief Assemble the unlit vertex stage with the same deformation as the lit stage.
 * @param instanced Whether the vertex stage reads matrices by native instance ID.
 */
inline std::string GlesMeshVertex(bool instanced = false) {
    return "#version 300 es\n" + GlesDeformationSource() + GlesMeshInstances(instanced) +
        glslTextureUv + R"glsl(
layout(location=0) in vec3 position;
layout(location=1) in vec2 uv;
layout(location=6) in vec2 uv1;
layout(location=7) in vec2 uv2;
layout(location=8) in vec2 uv3;
layout(location=9) in vec4 vertexColor;
uniform vec4 baseUv[2];
uniform mat4 transform;
out vec2 texcoord;
out vec4 interpolatedColor;
void main() {
#ifdef NXR_MESH_INSTANCES
    NxrRasterInstance instance = instances[gl_InstanceID];
    vec4 local = vec4(position, 1.0);
    gl_Position = instance.transform * local;
    interpolatedColor = vertexColor * instance.tint;
#else
    vec3 displaced = position;
    vec3 normal = vec3(0.0);
    vec3 tangent = vec3(0.0);
    NxrApplyMorph(displaced, normal, tangent);
    vec4 local = vec4(displaced, 1.0);
    if (skinned) {
        local = NxrSkinMatrix() * local;
    }
    gl_Position = transform * local;
    interpolatedColor = vertexColor;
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
    // Compare original coverage before applying opacity so fading keeps the cutout shape.
    if (texel.a < alphaThreshold) {
        discard;
    }
    float alpha = tint.a * (alphaThreshold < -1.0 ? texel.a : 1.0);
    float visibility = NxrFogVisibility(gl_FragCoord, sceneFog, noFog);
    outputColor = NxrFogged(vec4(texel.rgb * tint.rgb * alpha, alpha), sceneFog, visibility);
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
uniform vec2 filters;
uniform sampler2D image;
out vec4 outputColor;
void main() {
    vec4 color = texture(image, texcoord);
    float luma = dot(color.rgb, vec3(0.2126, 0.7152, 0.0722));
    outputColor = vec4(mix(color.rgb, vec3(luma), filters.x), color.a) * filters.y;
}
)glsl";

}  // namespace XOS::Nerion::Detail
#endif
