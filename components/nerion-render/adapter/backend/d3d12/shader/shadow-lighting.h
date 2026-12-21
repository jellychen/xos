/**
 * @file shadow-lighting.h
 * @brief D3D12 shadow lighting.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_D3D12_SHADER_SHADOW_LIGHTING_H
#define NXR_RENDER_ADAPTER_BACKEND_D3D12_SHADER_SHADOW_LIGHTING_H

namespace XOS::Nerion::Detail {

/**
 * @brief Constants mirrored by ShadowUniforms in the device's shadow binding.
 */
inline constexpr auto kD3D12ShadowLightingType = R"hlsl(
struct ShadowData {
    float4 atlas;
    float4 raster;
    float4 lights[NXR_RENDER_MAX_LIGHTS];
    float4 strengths[NXR_RENDER_SHADOW_FACES / 4];
    float4 penumbra[NXR_RENDER_SHADOW_FACES / 4];
    float4x4 transforms[NXR_RENDER_SHADOW_FACES];
    float4 cascades[NXR_RENDER_SHADOW_FACES];
    float4 viewDepth;
    float4 sampleBounds[NXR_RENDER_SHADOW_FACES];
};
)hlsl";

/**
 * @brief Depth sampling functions specialized by the surrounding backend shader.
 */
inline constexpr auto kD3D12ShadowLightingFunctions = R"hlsl(
#ifndef NXR_RENDER_SHADOW_PROJECT
#define NXR_RENDER_SHADOW_PROJECT(matrix, vector) ((matrix) * (vector))
#endif

// Select the atlas face using the same axis order as the point shadow cameras.
int NxrShadowFace(float3 ray) {
    float3 magnitude = abs(ray);
    if (magnitude.x >= magnitude.y && magnitude.x >= magnitude.z) {
        return ray.x >= 0.0 ? 0 : 1;
    }
    if (magnitude.y >= magnitude.z) {
        return ray.y >= 0.0 ? 2 : 3;
    }
    return ray.z >= 0.0 ? 4 : 5;
}

// Use a pixel-centered tile clamp so a lookup cannot sample a neighboring light.
float2 NxrShadowUV(NXR_RENDER_SHADOW_PARAMETERS int face, float3 clip, float2 offset, bool sharp) {
    float inset = shadowData.cascades[face].w;
    float width = shadowData.atlas.w - 2.0 * inset;
    float2 local = float2(clip.x * 0.5 + 0.5, NXR_RENDER_SHADOW_UV_Y(clip.y)) * width + inset;
    if (sharp) {
        // Snap in bottom-up coordinates with the same interpolation tolerance as GLES.
        float tolerance = shadowData.atlas.w * 4e-7;
        float bottomUp = (clip.y * 0.5 + 0.5) * width + inset;
        local = float2(floor(local.x + tolerance) + 0.5,
                       shadowData.atlas.w - (floor(bottomUp + tolerance) + 0.5));
    }
    local = clamp(local + offset, float2(0.5), float2(shadowData.atlas.w - 0.5));
    int columns = int(shadowData.atlas.x);
    float2 tile = float2(float(face % columns), float(face / columns)) * shadowData.atlas.w;
    return (tile + local) * shadowData.atlas.yz;
}

float NxrShadowTap(NXR_RENDER_SHADOW_PARAMETERS int face, float3 clip, float2 offset, bool sharp) {
    return NXR_RENDER_SHADOW_COMPARE(NxrShadowUV(NXR_RENDER_SHADOW_ARGUMENTS face, clip, offset, sharp), clip.z);
}

// Rotate a five-tap disk per pixel. Bilinear depth comparisons supply subtexel filtering.
float NxrShadowMapVisibility(NXR_RENDER_SHADOW_PARAMETERS int first, int face, float3 position,
                             float3 lightPosition, float3 normal, float2 pixel, float4 options, bool isPoint) {
    float3 ray = position - lightPosition;
    float4 projection = NXR_RENDER_SHADOW_PROJECT(shadowData.transforms[face], float4(position, 1.0));
    if (projection.w <= 0.0) {
        return 1.0;
    }
    float3 clip = projection.xyz / projection.w;
    if (max(abs(clip.x), abs(clip.y)) > 1.00001 || clip.z < 0.0 || clip.z > 1.0) {
        return 1.0;
    }
    float2 gradient = float2(0.0);
    if (shadowData.raster.w > 0.0 && options.w > 0.0 && !isPoint) {
        // Project two directions in the receiver plane. Dividing their homogeneous
        // derivatives by w cancels in the ratio used to solve dz / d(shadow texel).
        float3 axis = abs(normal.z) < 0.8 ? float3(0, 0, 1) : float3(0, 1, 0);
        float3 tangent = cross(normal, axis);
        float4 a = NXR_RENDER_SHADOW_PROJECT(shadowData.transforms[face], float4(tangent, 0.0));
        float4 b = NXR_RENDER_SHADOW_PROJECT(shadowData.transforms[face], float4(cross(normal, tangent), 0.0));
        float3 plane = cross(a.xyz - clip * a.w, b.xyz - clip * b.w);
        if (abs(plane.z) > 1e-6 * max(abs(plane.x), abs(plane.y)) && abs(plane.z) > 1e-12) {
            float width = shadowData.atlas.w - 2.0 * shadowData.cascades[face].w;
            gradient = clamp((-2.0 / width) * plane.xy / plane.z, float2(-0.002), float2(0.002));
            gradient.y = NXR_RENDER_SHADOW_OFFSET_Y(gradient.y);
            // A hardware bilinear comparison uses four different texel centers.
            clip.z -= abs(gradient.x) + abs(gradient.y);
        }
    }
    clip.z += options.y;
    // Outside the expanded caster extent every tap reads depth 1. A positive bias can
    // place the receiver past that clear depth, so keep the original comparison there.
    if (clip.z <= 1.0 && (uint(shadowData.raster.y) & (1u << uint(face))) != 0u) {
        float4 bounds = shadowData.sampleBounds[face];
        float2 outside = max(bounds.xy - clip.xy, clip.xy - bounds.zw);
        if (max(outside.x, outside.y) > 0.0) {
            if (shadowData.raster.z == 0.0) {
                return 1.0;
            }
            // With a rounded atlas reciprocal, keep hardware comparisons near shared edges.
            float inset = shadowData.cascades[face].w;
            float tileEdge = (1.0 - max(abs(clip.x), abs(clip.y))) *
                             (0.5 * shadowData.atlas.w - inset) + inset;
            if (tileEdge > options.w + 2.0) {
                return 1.0;
            }
        }
    }
    float strength = shadowData.strengths[first / 4][first % 4];
    if (options.w == 0.0) {
        return mix(1.0, NxrShadowTap(NXR_RENDER_SHADOW_ARGUMENTS face, clip, float2(0.0), true), strength);
    }

    float angle = fract(52.9829189 * fract(dot(pixel, float2(0.06711056, 0.00583715)))) * 6.28318530718;
    float2 rotation = float2(cos(angle), sin(angle));
    const float2 disk[5] = NXR_RENDER_SHADOW_DISK(
        float2(0.3162278, 0.0), float2(-0.4039096, 0.3700142),
        float2(0.0618193, -0.7043993), float2(0.5090570, 0.6639887),
        float2(-0.9341812, -0.1652443));
    float radius = options.w;
    float penumbra = shadowData.penumbra[face / 4][face % 4];
    if (penumbra > 0.0) {
        // Measure blocker separation in the orthographic map. Contacts retain a one-texel edge.
        // A stable disk in light space keeps camera motion from rotating the blocker search.
        bool stableDisk = shadowData.raster.w > 0.0;
        if (stableDisk) {
            rotation = float2(1.0, 0.0);
        }
        float blockers = 0.0;
        float separation = 0.0;
        for (int i = 0; i < 5; ++i) {
            float2 offset = float2(rotation.x * disk[i].x - rotation.y * disk[i].y,
                                   rotation.y * disk[i].x + rotation.x * disk[i].y) * radius;
            offset.y = NXR_RENDER_SHADOW_OFFSET_Y(offset.y);
            float depth = NXR_RENDER_SHADOW_READ(NxrShadowUV(NXR_RENDER_SHADOW_ARGUMENTS face, clip, offset, false));
            float gap = clip.z + dot(gradient, offset) - depth;
            separation += max(gap, 0.0);
            blockers += gap > 0.0 ? 1.0 : 0.0;
        }
        radius = min(radius, separation / max(1.0, blockers) * penumbra * shadowData.atlas.w);
        if (radius < 0.65) {
            // Reconstruct a compact, fixed contact footprint rather than snapping to one lookup.
            const float d = min(0.55, options.w * 0.5);
            const float visibility = (
                NxrShadowTap(NXR_RENDER_SHADOW_ARGUMENTS face, clip, float2(-d, -d), false) +
                NxrShadowTap(NXR_RENDER_SHADOW_ARGUMENTS face, clip, float2( d, -d), false) +
                NxrShadowTap(NXR_RENDER_SHADOW_ARGUMENTS face, clip, float2(-d,  d), false) +
                NxrShadowTap(NXR_RENDER_SHADOW_ARGUMENTS face, clip, float2( d,  d), false)) * 0.25;
            return mix(1.0, visibility, strength);
        }
        if (stableDisk) {
            // Split the projected sun into three equal-area rings. Four symmetric taps per
            // ring keep the filter centered, even when the sun covers several shadow texels.
            float coverage = 0.0;
            for (int ring = 0; ring < 3; ++ring) {
                float2 offset = (ring == 0 ? float2(0.4082483, 0.0) :
                    (ring == 1 ? float2(0.6123724, 0.3535534) :
                                 float2(0.4564355, 0.7905694))) * radius;
                for (int quadrant = 0; quadrant < 4; ++quadrant) {
                    float2 tap = float2(offset.x, NXR_RENDER_SHADOW_OFFSET_Y(offset.y));
                    coverage += NxrShadowTap(NXR_RENDER_SHADOW_ARGUMENTS face, clip + float3(0, 0, dot(gradient, tap)), tap, false);
                    offset = float2(-offset.y, offset.x);
                }
            }
            return mix(1.0, coverage / 12.0, strength);
        }
    }
    float3 tangent = float3(0.0);
    float3 bitangent = float3(0.0);
    if (isPoint) {
        float3 direction = NxrUnit(ray);
        float3 axis = abs(direction.x) > abs(direction.z) ? float3(0.0, 1.0, 0.0) : float3(1.0, 0.0, 0.0);
        tangent = NxrUnit(cross(direction, axis));
        bitangent = cross(direction, tangent);
    }
    float visibility = 0.0;
    for (int i = 0; i < 5; ++i) {
        float2 offset = float2(rotation.x * disk[i].x - rotation.y * disk[i].y,
                               rotation.y * disk[i].x + rotation.x * disk[i].y) * radius;
        if (isPoint) {
            // Cross cube seams in direction space, selecting the face independently per tap.
            float3 tapRay = ray + (tangent * offset.x + bitangent * offset.y) * (length(ray) / shadowData.atlas.w);
            int tapFace = first + NxrShadowFace(tapRay);
            float4 tap = NXR_RENDER_SHADOW_PROJECT(shadowData.transforms[tapFace], float4(lightPosition + tapRay, 1.0));
            float3 tapClip = tap.xyz / tap.w;
            tapClip.z += options.y;
            visibility += NxrShadowTap(NXR_RENDER_SHADOW_ARGUMENTS tapFace, tapClip, float2(0.0), false);
        } else {
            offset.y = NXR_RENDER_SHADOW_OFFSET_Y(offset.y);
            visibility += NxrShadowTap(NXR_RENDER_SHADOW_ARGUMENTS face, clip + float3(0, 0, dot(gradient, offset)), offset, false);
        }
    }
    return mix(1.0, visibility * 0.2, strength);
}

// Blend overlapping sun cascades back to front, including the fade to unshadowed far geometry.
float NxrShadowVisibility(NXR_RENDER_SHADOW_PARAMETERS int index, float3 position, float3 normal,
                          float3 lightPosition, float2 pixel) {
    float4 options = shadowData.lights[index];
    if (options.x == 0.0) {
        return 1.0;
    }
    int first = abs(int(options.x)) - 1;
    float3 biased = position + normal * options.z;
    if (shadowData.cascades[first].w > 0.0) {
        float depth = dot(shadowData.viewDepth, float4(position, 1.0));
        float visibility = 1.0;
        for (int layer = 1; layer >= 0; --layer) {
            int face = first + layer;
            float3 interval = shadowData.cascades[face].xyz;
            if (depth >= interval.x && depth < interval.y) {
                float shadow = NxrShadowMapVisibility(NXR_RENDER_SHADOW_ARGUMENTS first, face, biased,
                                                      lightPosition, normal, pixel, options, false);
                visibility = mix(shadow, visibility, smoothstep(interval.z, interval.y, depth));
            }
        }
        return visibility;
    }
    bool isPoint = options.x < 0.0;
    int face = first + (isPoint ? NxrShadowFace(biased - lightPosition) : 0);
    return NxrShadowMapVisibility(NXR_RENDER_SHADOW_ARGUMENTS first, face, biased,
                                  lightPosition, normal, pixel, options, isPoint);
}
#undef NXR_RENDER_SHADOW_PROJECT
)hlsl";

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_ADAPTER_BACKEND_D3D12_SHADER_SHADOW_LIGHTING_H
