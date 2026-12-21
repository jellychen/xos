/**
 * @file shaders.h
 * @brief GLSL sources corresponding to the embedded Vulkan graphics bytecode.
 */

#ifndef NXR_RENDER_ADAPTER_VULKAN_SHADERS_H
#define NXR_RENDER_ADAPTER_VULKAN_SHADERS_H

namespace XOS::Nerion::Detail {

/**
 * @brief Use the frame's zero-to-one camera transform without a GLES depth remap.
 */
inline constexpr auto basicVertex = R"glsl(#version 450
layout(location=0) in vec3 position;
#ifdef NXR_RENDER_VERTEX_COLORS
layout(location=7) in vec4 vertexColor;
#endif
#if defined(NXR_RENDER_VERTEX_COLORS) || defined(NXR_RENDER_MESH_INSTANCES)
layout(location=6) out vec4 interpolatedColor;
#endif
#ifdef NXR_RENDER_TEXTURED
layout(location=1) in vec2 uv;
layout(location=4) in vec2 uv1;
layout(location=5) in vec2 uv2;
layout(location=6) in vec2 uv3;
layout(location=0) out vec2 texcoord;
#endif
layout(push_constant) uniform DrawParameters { mat4 transform; vec4 tint; uvec4 offsets; vec4 baseUv[2]; } drawParameters;
layout(location=9) out vec3 hashPosition;
void main() {
    hashPosition = position;
#ifdef NXR_RENDER_MESH_INSTANCES
    const uint start = NxrInstanceStart(drawParameters.offsets, uint(gl_InstanceIndex));
    const mat4 transform = NxrInstanceClip(start, drawParameters.offsets);
    vec3 displaced = position;
    vec3 normal = vec3(0.0), tangent = vec3(0.0);
#ifdef NXR_RENDER_VERTEX_COLORS
    vec4 color = vertexColor;
#else
    vec4 color = vec4(1.0);
#endif
    NxrInstanceMorph(start, uint(gl_VertexIndex), drawParameters.offsets.w,
                     displaced, normal, tangent, color);
    gl_Position = transform * vec4(displaced, 1.0);
    interpolatedColor = color * NxrInstanceTint(start, drawParameters.offsets.w);
#else
    gl_Position = drawParameters.transform * vec4(position, 1.0);
#ifdef NXR_RENDER_VERTEX_COLORS
    interpolatedColor = vertexColor;
#endif
#endif
#ifdef NXR_RENDER_TEXTURED
    float channel = drawParameters.baseUv[0].w;
    bool secondary = channel >= 1.0 && channel <= 3.0;
    vec4 uv01 = vec4(uv, secondary ? uv1 : vec2(0.0));
    vec4 uv23 = secondary ? vec4(uv2, uv3) : vec4(0.0);
    texcoord = NxrTextureUv(uv01, uv23, drawParameters.baseUv[0], drawParameters.baseUv[1]);
#endif
}
)glsl";

/**
 * @brief Morph local positions before skinning using scalar-addressed immutable and frame buffers.
 */
inline constexpr auto deformedVertex = R"glsl(#version 450
layout(location=0) in vec3 position;
#ifdef NXR_RENDER_VERTEX_COLORS
layout(location=7) in vec4 vertexColor;
layout(location=6) out vec4 interpolatedColor;
#endif
#ifdef NXR_RENDER_TEXTURED
layout(location=1) in vec2 uv;
layout(location=4) in vec2 uv1;
layout(location=5) in vec2 uv2;
layout(location=6) in vec2 uv3;
layout(location=0) out vec2 texcoord;
#endif
layout(std430,set=0,binding=0) readonly buffer Geometry { uvec4 streams[]; };
layout(std430,set=0,binding=1) readonly buffer Pose { uvec4 data[]; };
layout(push_constant) uniform DrawParameters { mat4 transform; vec4 tint; uvec4 offsets; vec4 baseUv[2]; } drawParameters;

mat4 NxrJoint(uint joint, uint base) {
    uint i = base + joint * 4u;
    return mat4(uintBitsToFloat(data[i]), uintBitsToFloat(data[i+1u]),
                uintBitsToFloat(data[i+2u]), uintBitsToFloat(data[i+3u]));
}

layout(location=9) out vec3 hashPosition;
void main() {
    hashPosition = position;
    const uint index = uint(gl_VertexIndex);
    const uvec4 offsets = drawParameters.offsets;
    vec3 displaced = position;
#ifdef NXR_RENDER_VERTEX_COLORS
    vec4 color = vertexColor;
#endif
    uint first = offsets.z;
    uint count = offsets.w & 0x7fffffffu;
    if (count != 0u && data[first].z == 0xfffffffdu) {
        // Even a depth pipeline without color must skip the tagged base multiplier.
#ifdef NXR_RENDER_VERTEX_COLORS
        color.rgb *= uintBitsToFloat(data[first].xyw);
#endif
        ++first;
        --count;
    }
    for (uint k = 0; k < count; ++k) {
        uvec4 entry = data[first+k];
        if (entry.x != 0xffffffffu) {
            displaced += uintBitsToFloat(streams[entry.x+index]).xyz * uintBitsToFloat(entry.w);
        }
#ifdef NXR_RENDER_VERTEX_COLORS
        // The same vertex alpha feeds the camera and the depth-only cutout shader.
        if (entry.z == 0xfffffffeu) {
            color += uintBitsToFloat(streams[entry.y+index]) * uintBitsToFloat(entry.w);
        }
#endif
    }
    vec4 local = vec4(displaced, 1.0);
    if (offsets.x != 0xffffffffu) {
        uint start = offsets.x + index * 2u;
        uvec4 joints = uvec4(uintBitsToFloat(streams[start]));
        vec4 weights = uintBitsToFloat(streams[start+1u]);
        mat4 skin = NxrJoint(joints.x, offsets.y) * weights.x + NxrJoint(joints.y, offsets.y) * weights.y
                  + NxrJoint(joints.z, offsets.y) * weights.z + NxrJoint(joints.w, offsets.y) * weights.w;
        local = skin * local;
    }
    gl_Position = drawParameters.transform * local;
#ifdef NXR_RENDER_VERTEX_COLORS
    interpolatedColor = color;
#endif
#ifdef NXR_RENDER_TEXTURED
    float channel = drawParameters.baseUv[0].w;
    bool secondary = channel >= 1.0 && channel <= 3.0;
    vec4 uv01 = vec4(uv, secondary ? uv1 : vec2(0.0));
    vec4 uv23 = secondary ? vec4(uv2, uv3) : vec4(0.0);
    texcoord = NxrTextureUv(uv01, uv23, drawParameters.baseUv[0], drawParameters.baseUv[1]);
#endif
}
)glsl";

/**
 * @brief Modulate the material tint with its optional map, then premultiply linear color.
 */
inline constexpr auto basicFragment = R"glsl(#version 450
#ifdef NXR_RENDER_VERTEX_COLORS
layout(location=6) in vec4 interpolatedColor;
#endif
#ifdef NXR_RENDER_TEXTURED
layout(set=1,binding=0) uniform sampler2D baseMap;
layout(location=0) in vec2 texcoord;
#endif
layout(push_constant) uniform DrawParameters { mat4 transform; vec4 tint; uvec4 offsets; vec4 baseUv[2]; } drawParameters;
#ifndef NXR_RENDER_SHADOW_MASK
layout(location=9) in vec3 hashPosition;
layout(location=0) out vec4 outputColor;
#endif
void main() {
#ifndef NXR_RENDER_SHADOW_MASK
    bool alphaToCoverage = rasterMaterial.coverage.x > 0.0;
    float clipCoverage = NxrCameraCoverage(
        gl_FragCoord, sceneRaster.clipping, rasterMaterial.clipping, alphaToCoverage);
    if (clipCoverage == 0.0) {
        discard;
    }
#else
    if (NxrSceneClipped(gl_FragCoord, rasterMaterial.clipping)) {
        discard;
    }
#endif
    vec4 texel = vec4(1.0);
#ifdef NXR_RENDER_TEXTURED
#ifndef NXR_RENDER_SHADOW_MASK
    if (drawParameters.baseUv[0].w == -2.0) {
        // Both the viewport and capture texture rows are top-down when rasterized by Vulkan.
        vec2 source = gl_FragCoord.xy * drawParameters.baseUv[0].xy - drawParameters.baseUv[1].xy;
        vec3 base = texture(baseMap, vec2(1.0 - source.x, source.y)).rgb;
        vec4 tint = drawParameters.tint;
        vec3 reflected = mix(2.0 * base * tint.rgb, 1.0 - 2.0 * (1.0 - base) * (1.0 - tint.rgb),
            step(vec3(0.5), base));
        outputColor = vec4(reflected * tint.a, tint.a);
        return;
    }
#endif
    texel = texture(baseMap, texcoord);
#endif
#ifdef NXR_RENDER_VERTEX_COLORS
    texel *= interpolatedColor;
#endif
    float threshold = drawParameters.baseUv[1].w;
#ifndef NXR_RENDER_SHADOW_MASK
    if (rasterMaterial.coverage.z > 0.0) {
        vec4 tint = drawParameters.tint;
        float alpha = tint.a * texel.a * clipCoverage;
        if (alphaToCoverage) {
            alpha = NxrAlphaCoverage(alpha, threshold);
        }
        float hash = NxrAlphaHashThreshold(hashPosition);
        if (alpha < hash || (!alphaToCoverage && alpha < threshold)) {
            discard;
        }
        float visibility = NxrFogVisibility(gl_FragCoord, sceneRaster.fog,
            (drawParameters.offsets.w & 0x80000000u) != 0u);
        bool blend = rasterMaterial.coverage.y > 0.0;
        outputColor = NxrCoverageColor(vec4(texel.rgb * tint.rgb, blend ? alpha : 1.0),
                                       sceneRaster.fog, visibility, blend);
        return;
    }
    if (alphaToCoverage) {
        vec4 tint = drawParameters.tint;
        float coverage = tint.a * clipCoverage * (threshold == -1.0 ? 1.0 : texel.a);
        float alpha = NxrAlphaCoverage(coverage, threshold);
        if (alpha == 0.0) {
            discard;
        }
        float visibility = NxrFogVisibility(gl_FragCoord, sceneRaster.fog,
            (drawParameters.offsets.w & 0x80000000u) != 0u);
        outputColor = NxrCoverageColor(vec4(texel.rgb * tint.rgb, alpha), sceneRaster.fog,
                                       visibility, rasterMaterial.coverage.y > 0.0);
        return;
    }
#endif
    if (texel.a < threshold) {
        discard;
    }
#ifndef NXR_RENDER_SHADOW_MASK
    float alpha = drawParameters.tint.a * (threshold < -1.0 ? texel.a : 1.0);
    float visibility = NxrFogVisibility(gl_FragCoord, sceneRaster.fog,
        (drawParameters.offsets.w & 0x80000000u) != 0u);
    outputColor = NxrUnlitFogged(vec4(texel.rgb * drawParameters.tint.rgb, alpha),
                           sceneRaster.fog, visibility);
#endif
}
)glsl";

/**
 * @brief Cover the destination viewport with top-down normalized texture coordinates.
 */
inline constexpr auto compositeVertex = R"glsl(#version 450
layout(location=0) out vec2 texcoord;
void main() {
    texcoord = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    gl_Position = vec4(texcoord * 2.0 - 1.0, 0.0, 1.0);
}
)glsl";

/**
 * @brief Resolve the four stored display samples at the original framebuffer coordinate.
 * @details Keep the sum in floating point until the final normalized attachment write.
 */
inline constexpr auto canvasResolveFragment = R"glsl(#version 450
layout(set=0,binding=0) uniform sampler2DMS samples;
layout(location=0) out vec4 outputColor;
void main() {
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    outputColor = 0.25 * (texelFetch(samples, pixel, 0) + texelFetch(samples, pixel, 1)
                        + texelFetch(samples, pixel, 2) + texelFetch(samples, pixel, 3));
}
)glsl";

/**
 * @brief Apply view filters to a premultiplied source before blending it over the destination.
 */
inline constexpr auto compositeFragment = R"glsl(#version 450
layout(set=0,binding=0) uniform sampler2D image;
layout(push_constant) uniform Filters { float grayscale; float opacity; vec2 offset; } filters;
layout(location=0) in vec2 texcoord;
layout(location=0) out vec4 outputColor;
void main() {
    vec4 color;
    vec2 offset = filters.offset;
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
    float luminance = dot(color.rgb, vec3(0.2126, 0.7152, 0.0722));
    outputColor = vec4(mix(color.rgb, vec3(luminance), filters.grayscale), color.a) * filters.opacity;
}
)glsl";

}  // namespace XOS::Nerion::Detail

#endif
