/**
 * @file shaders.h
 * @brief GLSL sources corresponding to the embedded Vulkan graphics bytecode.
 */

#ifndef NXR_ADAPTER_VULKAN_SHADERS_H
#define NXR_ADAPTER_VULKAN_SHADERS_H

namespace XOS::Nerion::Detail {

/**
 * @brief Use the frame's zero-to-one camera transform without a GLES depth remap.
 */
inline constexpr auto basicVertex = R"glsl(#version 450
layout(location=0) in vec3 position;
#ifdef NXR_VERTEX_COLORS
layout(location=7) in vec4 vertexColor;
#endif
#if defined(NXR_VERTEX_COLORS) || defined(NXR_MESH_INSTANCES)
layout(location=6) out vec4 interpolatedColor;
#endif
#ifdef NXR_TEXTURED
layout(location=1) in vec2 uv;
layout(location=4) in vec2 uv1;
layout(location=5) in vec2 uv2;
layout(location=6) in vec2 uv3;
layout(location=0) out vec2 texcoord;
#endif
layout(push_constant) uniform DrawParameters { mat4 transform; vec4 tint; uvec4 offsets; vec4 baseUv[2]; } drawParameters;
void main() {
#ifdef NXR_MESH_INSTANCES
    const uint start = drawParameters.offsets.x + uint(gl_InstanceIndex) * 13u;
    const mat4 transform = NxrInstanceClip(start, uintBitsToFloat(drawParameters.offsets.yz));
    gl_Position = transform * vec4(position, 1.0);
    interpolatedColor = instanceWords[start + 12u];
#ifdef NXR_VERTEX_COLORS
    interpolatedColor *= vertexColor;
#endif
#else
    gl_Position = drawParameters.transform * vec4(position, 1.0);
#ifdef NXR_VERTEX_COLORS
    interpolatedColor = vertexColor;
#endif
#endif
#ifdef NXR_TEXTURED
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
#ifdef NXR_VERTEX_COLORS
layout(location=7) in vec4 vertexColor;
layout(location=6) out vec4 interpolatedColor;
#endif
#ifdef NXR_TEXTURED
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

void main() {
    const uint index = uint(gl_VertexIndex);
    const uvec4 offsets = drawParameters.offsets;
    vec3 displaced = position;
    for (uint k = 0; k < (offsets.w & 0x7fffffffu); ++k) {
        uvec4 entry = data[offsets.z+k];
        if (entry.x != 0xffffffffu) {
            displaced += uintBitsToFloat(streams[entry.x+index]).xyz * uintBitsToFloat(entry.w);
        }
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
#ifdef NXR_VERTEX_COLORS
    interpolatedColor = vertexColor;
#endif
#ifdef NXR_TEXTURED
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
#ifdef NXR_VERTEX_COLORS
layout(location=6) in vec4 interpolatedColor;
#endif
#ifdef NXR_TEXTURED
layout(set=1,binding=0) uniform sampler2D baseMap;
layout(location=0) in vec2 texcoord;
#endif
layout(push_constant) uniform DrawParameters { mat4 transform; vec4 tint; uvec4 offsets; vec4 baseUv[2]; } drawParameters;
#ifndef NXR_SHADOW_MASK
layout(location=0) out vec4 outputColor;
#endif
void main() {
    vec4 texel = vec4(1.0);
#ifdef NXR_TEXTURED
#ifndef NXR_SHADOW_MASK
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
#ifdef NXR_VERTEX_COLORS
    texel *= interpolatedColor;
#endif
    float threshold = drawParameters.baseUv[1].w;
    if (texel.a < threshold) {
        discard;
    }
#ifndef NXR_SHADOW_MASK
    float alpha = drawParameters.tint.a * (threshold < -1.0 ? texel.a : 1.0);
    float visibility = NxrFogVisibility(gl_FragCoord, sceneFog,
        (drawParameters.offsets.w & 0x80000000u) != 0u);
    outputColor = NxrFogged(vec4(texel.rgb * drawParameters.tint.rgb * alpha, alpha),
                           sceneFog, visibility);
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
 * @brief Apply view filters to a premultiplied source before blending it over the destination.
 */
inline constexpr auto compositeFragment = R"glsl(#version 450
layout(set=0,binding=0) uniform sampler2D image;
layout(push_constant) uniform Filters { float grayscale; float opacity; } filters;
layout(location=0) in vec2 texcoord;
layout(location=0) out vec4 outputColor;
void main() {
    vec4 color = texture(image, texcoord);
    float luminance = dot(color.rgb, vec3(0.2126, 0.7152, 0.0722));
    outputColor = vec4(mix(color.rgb, vec3(luminance), filters.grayscale), color.a) * filters.opacity;
}
)glsl";

}  // namespace XOS::Nerion::Detail

#endif
