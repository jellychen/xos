/**
 * @file screen-space-ambient-occlusion.h
 * @brief Estimates contact obscurance from opaque depth and geometric orientation.
 */

#ifndef NXR_RENDER_ADAPTER_METAL_SCREEN_SPACE_AMBIENT_OCCLUSION_H
#define NXR_RENDER_ADAPTER_METAL_SCREEN_SPACE_AMBIENT_OCCLUSION_H

namespace XOS::Nerion::Detail {

/**
 * @brief Bind the shared horizon gather to a Metal depth texture.
 */
inline constexpr auto metalHorizonOcclusionInputs = R"msl(
#define NXR_RENDER_AO_FILTER_TEXTURES , depth2d<float> depthTexture, texture2d<float> surface, texture2d<float> occlusion
#define NXR_RENDER_AO_VALUE(q) occlusion.read(uint2(q))
#define NXR_RENDER_AO_NORMAL(q) surface.read(uint2(q)).xyz
#define NXR_RENDER_AO_DEPTH_INPUT , depth2d<float> depthTexture
#define NXR_RENDER_AO_READ_DEPTH(pixel) depthTexture.read(uint2(pixel))
#define NXR_RENDER_AO_OUTSIDE(q, extent) (any(q < 0) || any(q >= extent))
#define NXR_RENDER_AO_SAME(q, pixel) all(q == pixel)
#define NXR_RENDER_AO_ANGLE(y, x) atan2(y, x)
)msl";

/**
 * @brief Gather half-resolution contact occlusion and resolve it against ambient light.
 */
inline constexpr auto metalScreenSpaceAmbientOcclusion = R"msl(
fragment float4 AmbientOcclusionGatherFragment(Varying in [[stage_in]],
    constant IndirectLightUniforms& view [[buffer(0)]],
    depth2d<float> depth [[texture(1)]], texture2d<float> surface [[texture(2)]],
    texture2d<float> ambient [[texture(3)]]) {
    const uint2 extent = uint2(surface.get_width(), surface.get_height());
    const uint2 cell = uint2(in.position.xy);
    const uint2 pixel = DiffuseGuidePixel(cell, extent, uint(view.resolve.z));
    const float d = depth.read(pixel);
    if (d >= 1.0 || NxrMaxComponent(ambient.read(pixel).rgb) <= 0.001) {
        return float4(0.0);
    }
    const float3 center = NxrAoWorld(int2(pixel), d, int2(extent), view.clipToWorld);
    const float3 normal = NxrUnit(surface.read(pixel).xyz);
    const float z = view.projection.x > 0.0 ? 1.0 : ScreenEyeDepth(d, view.trace, false);
    const float radius = view.trace.z;
    const float radiusPixels = min(abs(view.resolve.y) * radius / z, float(max(extent.x, extent.y)));
    if (view.resolve.y < 0.0) {
        const float amount = NxrHorizonObscurance(int2(pixel), int2(cell), int2(extent), center,
            normal, view.clipToWorld, radius, radiusPixels, view.trace.w, depth);
        return float4(amount, 0.0, 0.0, 1.0);
    }
    const float inverseRadiusSquared = 1.0 / (radius * radius);
    // Four interleaved rotations distribute the spiral across directions. Every interior
    // binomial filter footprint receives the same contribution from each rotation.
    constexpr float2 rotations[] = {
        float2(1, 0), float2(0, 1), float2(0, -1), float2(-1, 0)
    };
    const float2 rotation = rotations[(cell.x & 1u) | ((cell.y & 1u) << 1u)];
    // Precomputed golden-angle spiral with linearly spaced radii.
    constexpr float2 offsets[] = {
        float2(0.1000000, 0.0000000), float2(-0.1474738, -0.1350981),
        float2(0.0262277, 0.2988513), float2(0.2433756, -0.3174403),
        float2(-0.4923567, 0.0870910), float2(0.5062532, 0.3220369),
        float2(-0.1817230, -0.6760006), float2(-0.3687257, 0.7099587),
        float2(0.8453892, -0.3087347), float2(-0.9243455, -0.3815565)
    };
    float obscurance = 0.0;
    for (const float2 offset : offsets) {
        const float2 delta = offset * rotation.x + float2(-offset.y, offset.x) * rotation.y;
        const int2 q = int2(pixel) + int2(round(radiusPixels * delta));
        if (any(q < 0) || any(q >= int2(extent)) || all(q == int2(pixel))) {
            continue;
        }
        const float other = depth.read(uint2(q));
        if (other >= 1.0) {
            continue;
        }
        const float3 direction = NxrAoWorld(q, other, int2(extent), view.clipToWorld) - center;
        const float distanceSq = dot(direction, direction);
        const float height = max(0.0, dot(direction, normal) - view.trace.w);
        const float attenuation = max(0.0, 1.0 - distanceSq * inverseRadiusSquared);
        obscurance += height * rsqrt(max(distanceSq, 1e-5)) * attenuation * attenuation;
    }
    return float4(obscurance * 0.3, 0.0, 0.0, 1.0);
}

// Average the interleaved taps at gather resolution. Stop at changes of surface orientation or
// depth to avoid dark halos above silhouettes and across the floor's contact edges.
fragment float4 AmbientOcclusionFilterFragment(Varying in [[stage_in]],
    constant IndirectLightUniforms& view [[buffer(0)]],
    texture2d<float> occlusion [[texture(0)]], depth2d<float> depth [[texture(1)]],
    texture2d<float> surface [[texture(2)]]) {
    const uint2 cell = uint2(in.position.xy);
    if (view.resolve.y < 0.0) {
        const uint2 extent = uint2(surface.get_width(), surface.get_height());
        const uint2 pixel = DiffuseGuidePixel(cell, extent, uint(view.resolve.z));
        const float z = view.projection.x > 0.0 ? 1.0 : ScreenEyeDepth(depth.read(pixel), view.trace, false);
        return NxrAoFilter(int2(cell), int2(extent), int(view.resolve.z), view.trace.z,
                           -view.resolve.y * view.trace.z / z, view.clipToWorld, depth, surface, occlusion);
    }
    const float4 base = occlusion.read(cell);
    if (base.a == 0.0) {
        return base;
    }
    const uint2 extent = uint2(surface.get_width(), surface.get_height());
    const int2 last = int2(occlusion.get_width() - 1u, occlusion.get_height() - 1u);
    const uint stride = uint(view.resolve.z);
    const uint2 pixel = DiffuseGuidePixel(cell, extent, stride);
    const bool orthographic = view.projection.x > 0.0;
    const float centerDepth = ScreenEyeDepth(depth.read(pixel), view.trace, orthographic);
    const float3 normal = NxrUnit(surface.read(pixel).xyz);
    float weighted = 4.0 * base.r;
    float total = 4.0;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            const int2 neighbor = int2(cell) + int2(x, y);
            if ((x == 0 && y == 0) || any(neighbor < 0) || any(neighbor > last)) {
                continue;
            }
            const uint2 q = uint2(neighbor);
            const float4 sample = occlusion.read(q);
            if (sample.a == 0.0) {
                continue;
            }
            const uint2 guide = DiffuseGuidePixel(q, extent, stride);
            const float guideDepth = ScreenEyeDepth(depth.read(guide), view.trace, orthographic);
            const float alignment = dot(normal, surface.read(guide).xyz);
            const float depthWeight = 1.0 - smoothstep(0.0, 0.025 + 0.025 * centerDepth,
                abs(guideDepth - centerDepth));
            const float weight = (x == 0 || y == 0 ? 2.0 : 1.0) * depthWeight *
                smoothstep(0.75, 0.98, alignment);
            weighted += sample.r * weight;
            total += weight;
        }
    }
    return float4(weighted / total, 0.0, 0.0, 1.0);
}

fragment float4 AmbientOcclusionResolveFragment(Varying in [[stage_in]],
    constant IndirectLightUniforms& view [[buffer(0)]],
    texture2d<float> occlusion [[texture(0)]], depth2d<float> depth [[texture(1)]],
    texture2d<float> surface [[texture(2)]], texture2d<float> ambient [[texture(3)]]) {
    const uint2 pixel = uint2(in.position.xy);
    const float3 irradiance = ambient.read(pixel).rgb;
    if (NxrMaxComponent(irradiance) <= 0.001) {
        return float4(0.0);
    }
    const float amount = FilterScreenDiffuse(pixel, view, occlusion, depth, surface).r;
    // Subtractive RGB blending removes only the occluded ambient and IBL contribution.
    return float4(irradiance * saturate(amount * view.resolve.x), 0.0);
}
)msl";

}  // namespace XOS::Nerion::Detail
#endif
