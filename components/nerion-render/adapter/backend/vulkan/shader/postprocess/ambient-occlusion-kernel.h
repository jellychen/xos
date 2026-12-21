/**
 * @file ambient-occlusion-kernel.h
 * @brief Vulkan ambient occlusion kernel.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_POSTPROCESS_AMBIENT_OCCLUSION_KERNEL_H
#define NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_POSTPROCESS_AMBIENT_OCCLUSION_KERNEL_H

namespace XOS::Nerion::Detail {

/**
 * @brief Bind the horizon gather to GLSL types and top-down depth sampling.
 */
inline constexpr auto kVulkanHorizonOcclusionInputs = R"glsl(
#define float2 vec2
#define float3 vec3
#define float4 vec4
#define float4x4 mat4
#define int2 ivec2
#define NXR_RENDER_AO_FILTER_TEXTURES
#define NXR_RENDER_AO_VALUE(q) AoRead(obscuranceImage, q)
#define NXR_RENDER_AO_NORMAL(q) AoRead(normalImage, q).xyz
#define NXR_RENDER_AO_DEPTH_INPUT
#define NXR_RENDER_AO_READ_DEPTH(pixel) AoRead(depthImage, pixel).r
#define NXR_RENDER_AO_OUTSIDE(q, extent) (any(lessThan(q, ivec2(0))) || any(greaterThanEqual(q, extent)))
#define NXR_RENDER_AO_SAME(q, pixel) all(equal(q, pixel))
#define NXR_RENDER_AO_ANGLE(y, x) atan(y, x)
)glsl";

/**
 * @brief Evaluate the opaque AO gather, filter and resolve with backend-provided texel access.
 */
inline constexpr auto kVulkanAmbientOcclusion = R"glsl(
ivec2 GuidePixel(ivec2 cell, ivec2 extent) {
    int stride = int(resolve.z);
    return min(cell * stride + stride / 2, extent - 1);
}

float EyeDepth(float depth) {
    return resolve.w > 0.0 ? mix(trace.x, trace.y, depth)
                           : trace.x * trace.y / (trace.y - depth * (trace.y - trace.x));
}

vec3 UnitNormal(ivec2 pixel) {
    vec3 normal = AoRead(normalImage, pixel).xyz;
    return normal * inversesqrt(max(dot(normal, normal), 1e-8));
}

#if defined(NXR_RENDER_AO_GATHER)
void main() {
    ivec2 extent = textureSize(depthImage, 0);
    int stride = int(resolve.z);
    ivec2 cell = AoOutputPixel((extent + stride - 1) / stride);
    ivec2 pixel = GuidePixel(cell, extent);
    float depth = AoRead(depthImage, pixel).r;
    vec3 ambient = NxrScreenAmbient(AoReadResponse(pixel));
    if (depth >= 1.0 || max(max(ambient.r, ambient.g), ambient.b) <= 0.001) {
        outputColor = vec4(0.0);
        return;
    }
    vec3 center = NxrAoWorld(pixel, depth, extent, clipToWorld);
    vec3 normal = UnitNormal(pixel);
    float z = resolve.w > 0.0 ? 1.0 : EyeDepth(depth);
    float radiusPixels = min(abs(resolve.y) * trace.z / z, float(max(extent.x, extent.y)));
    // The sign selects the gather without growing the push constant block.
    if (resolve.y < 0.0) {
        float amount = NxrHorizonObscurance(
            pixel, cell, extent, center, normal, clipToWorld, trace.z, radiusPixels, trace.w);
        outputColor = vec4(amount, 0.0, 0.0, 1.0);
        return;
    }
    float inverseRadiusSquared = 1.0 / (trace.z * trace.z);
    // Match the Metal interleaved golden-angle spiral and normalize after the gather.
    const vec2 rotations[] = vec2[](vec2(1, 0), vec2(0, 1), vec2(0, -1), vec2(-1, 0));
    const vec2 offsets[] = vec2[](
        vec2(0.1000000, 0.0000000), vec2(-0.1474738, -0.1350981),
        vec2(0.0262277, 0.2988513), vec2(0.2433756, -0.3174403),
        vec2(-0.4923567, 0.0870910), vec2(0.5062532, 0.3220369),
        vec2(-0.1817230, -0.6760006), vec2(-0.3687257, 0.7099587),
        vec2(0.8453892, -0.3087347), vec2(-0.9243455, -0.3815565));
    vec2 rotation = rotations[(cell.x & 1) | ((cell.y & 1) << 1)];
    float obscurance = 0.0;
    for (int i = 0; i < 10; ++i) {
        vec2 offset = offsets[i];
        vec2 delta = offset * rotation.x + vec2(-offset.y, offset.x) * rotation.y;
        ivec2 q = pixel + ivec2(round(radiusPixels * delta));
        if (any(lessThan(q, ivec2(0))) || any(greaterThanEqual(q, extent)) ||
            all(equal(q, pixel))) {
            continue;
        }
        float other = AoRead(depthImage, q).r;
        if (other < 1.0) {
            vec3 direction = NxrAoWorld(q, other, extent, clipToWorld) - center;
            float distanceSquared = dot(direction, direction);
            float height = max(0.0, dot(direction, normal) - trace.w);
            float attenuation = max(0.0, 1.0 - distanceSquared * inverseRadiusSquared);
            obscurance += height * inversesqrt(max(distanceSquared, 1e-5)) *
                         attenuation * attenuation;
        }
    }
    outputColor = vec4(obscurance * 0.3, 0.0, 0.0, 1.0);
}
#elif defined(NXR_RENDER_AO_FILTER)
void main() {
    ivec2 cell = AoOutputPixel(textureSize(obscuranceImage, 0));
    if (resolve.y < 0.0) {
        ivec2 extent = textureSize(depthImage, 0);
        ivec2 pixel = GuidePixel(cell, extent);
        float z = resolve.w > 0.0 ? 1.0 : EyeDepth(AoRead(depthImage, pixel).r);
        outputColor = NxrAoFilter(cell, extent, int(resolve.z), trace.z,
                                 -resolve.y * trace.z / z, clipToWorld);
        return;
    }
    vec4 base = AoRead(obscuranceImage, cell);
    if (base.a == 0.0) {
        outputColor = base;
        return;
    }
    ivec2 extent = textureSize(depthImage, 0);
    ivec2 last = textureSize(obscuranceImage, 0) - 1;
    ivec2 center = GuidePixel(cell, extent);
    float depth = EyeDepth(AoRead(depthImage, center).r);
    vec3 normal = UnitNormal(center);
    float value = 4.0 * base.r;
    float total = 4.0;
    // Average the rotated taps on each surface, stopping at silhouettes and contact edges.
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            ivec2 q = cell + ivec2(x, y);
            if ((x == 0 && y == 0) || any(lessThan(q, ivec2(0))) || any(greaterThan(q, last))) {
                continue;
            }
            vec4 sampleValue = AoRead(obscuranceImage, q);
            ivec2 guide = GuidePixel(q, extent);
            float difference = abs(EyeDepth(AoRead(depthImage, guide).r) - depth);
            float weight = (x == 0 || y == 0 ? 2.0 : 1.0) * sampleValue.a *
                (1.0 - smoothstep(0.0, 0.025 + 0.025 * depth, difference)) *
                smoothstep(0.75, 0.98, dot(normal, AoRead(normalImage, guide).xyz));
            value += sampleValue.r * weight;
            total += weight;
        }
    }
    outputColor = vec4(value / total, 0.0, 0.0, 1.0);
}
#else
void main() {
    ivec2 pixel = AoOutputPixel(textureSize(depthImage, 0));
    vec3 ambient = NxrScreenAmbient(AoReadResponse(pixel));
    if (max(max(ambient.r, ambient.g), ambient.b) <= 0.001) {
        outputColor = vec4(0.0);
        return;
    }
    ivec2 extent = textureSize(depthImage, 0);
    ivec2 last = textureSize(obscuranceImage, 0) - 1;
    vec2 coordinate = (vec2(pixel) - float(int(resolve.z) / 2)) / resolve.z;
    ivec2 first = ivec2(floor(coordinate));
    vec2 fraction = fract(coordinate);
    float depth = EyeDepth(AoRead(depthImage, pixel).r);
    vec3 normal = UnitNormal(pixel);
    float value = 0.0;
    float total = 0.0;
    // Upsample against the same depth and normal guides so halos cannot bleed across a surface.
    for (int y = 0; y < 2; ++y) {
        for (int x = 0; x < 2; ++x) {
            ivec2 cell = clamp(first + ivec2(x, y), ivec2(0), last);
            vec4 sampleValue = AoRead(obscuranceImage, cell);
            ivec2 guide = GuidePixel(cell, extent);
            float difference = abs(EyeDepth(AoRead(depthImage, guide).r) - depth);
            vec2 spatial = mix(1.0 - fraction, fraction, bvec2(x != 0, y != 0));
            float weight = spatial.x * spatial.y * sampleValue.a *
                (1.0 - smoothstep(0.0, 0.045 + 0.03 * depth, difference)) *
                smoothstep(0.8, 1.0, dot(normal, UnitNormal(guide)));
            value += sampleValue.r * weight;
            total += weight;
        }
    }
    // Reverse-subtract only ambient RGB and leave the destination alpha unchanged.
    outputColor = vec4(ambient * clamp(value * resolve.x / max(total, 0.05), 0.0, 1.0), 0.0);
}
#endif
)glsl";

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_POSTPROCESS_AMBIENT_OCCLUSION_KERNEL_H
