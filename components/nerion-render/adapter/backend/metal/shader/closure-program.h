/**
 * @file closure-program.h
 * @brief Translate textured leaf and branch programs for Metal forward shading.
 */

#ifndef NXR_RENDER_ADAPTER_METAL_CLOSURE_PROGRAM_H
#define NXR_RENDER_ADAPTER_METAL_CLOSURE_PROGRAM_H

#include "program-emitter.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Emit a single interpreter for closure weights and surface channels.
 * @return Fragment functions using one image table and UV transform per texture view.
 * @throws std::domain_error When an arithmetic opcode has no Metal translation.
 */
inline std::string MetalClosureProgram() {
    return R"msl(
struct NxrClosureImage {
    texture2d<float> image;
    sampler filter;
};

/*
 * The original nonuniform grid is stored in the first row and column.
 * A shared knot belongs to the interval on its left.
 */
uint NxrIesInterval(texture2d<float> table, uint2 axis, uint count, thread float& angle) {
    uint lo = 0u, hi = count - 1u;
    while (lo < hi) {
        const uint mid = (lo + hi) >> 1u;
        const float4 bounds = table.read(axis * (mid + 1u));
        if (angle > bounds.b + bounds.a / 4096.0f) {
            lo = mid + 1u;
        } else {
            hi = mid;
        }
    }
    const float4 pair = table.read(axis * (lo + 1u));
    const float2 span = pair.rb + pair.ga / 4096.0f;
    angle = span.y > span.x ? saturate((angle - span.x) / (span.y - span.x)) : 0.0f;
    return lo;
}

float NxrIesColumn(texture2d<float> table, uint x, uint y, float t) {
    const float4 q = table.read(uint2(x, y)) + table.read(uint2(x, y + 1u)) / 4096.0f;
    return q.x + t * (q.y + t * (q.z + t * q.w));
}

float NxrIesIntensity(texture2d<float> table, float u, float v) {
    const uint width = table.get_width();
    const uint2 counts = uint2(width == 2u ? 0u : width - 4u, table.get_height() / 2u);
    const uint y = 2u * NxrIesInterval(table, uint2(0u, 1u), counts.y, v) + 1u;
    if (!counts.x) {
        return max(NxrIesColumn(table, 1u, y, v), 0.0f) / 2048.0f;
    }
    const uint x = NxrIesInterval(table, uint2(1u, 0u), counts.x, u);
    const float a = NxrIesColumn(table, x + 1u, y, v);
    const float b = NxrIesColumn(table, x + 2u, y, v);
    const float c = NxrIesColumn(table, x + 3u, y, v);
    const float d = NxrIesColumn(table, x + 4u, y, v);
    const float slope = 0.5f * (c - a), delta = c - b;
    const float bend = 0.5f * (d - b) + slope - 2.0f * delta;
    return max(b + u * (slope + u * (delta - slope + (u - 1.0f) * bend)), 0.0f) / 2048.0f;
}

// A fragment either retains all graph outputs or reuses the lanes for individual programs.
typedef float NxrClosureLanes[)msl" +
           std::to_string(ShaderProgram::kLanes) + R"msl(];

/*
 * The texel table follows the four fixed maps of every leaf. The transform
 * rows are indexed by view, even when several views share one native image.
 */
float3 NxrClosureSignal(constant float4* root, const device NxrClosureImage* images,
                        float4 uv01, float4 uv23, constant float4* code, uint count,
                        float cosine, bool front, float travel, float3 cameraPosition,
                        NxrGeometryFrame hitFields, thread float* lanes) {
    float result = 0;
    /*
     * Raycast vector operands are staged privately. Neither row writes a scalar lane.
     */
    float3 castOrigin = float3(0.0f);
    float3 castDirection = float3(0.0f);
    for (uint i = 0; i < count; ++i) {
        const float4 row = code[i];
        const uint flags = uint(row.x);
        const float a = (flags & 64u) ? lanes[uint(row.y)] : row.y;
        const float b = (flags & 128u) ? lanes[uint(row.z)] : row.z;
        const float c = (flags & 256u) ? lanes[uint(row.w)] : row.w;
        switch (flags & 63u) {
)msl" + EmitMetalCases() +
           R"msl(
        case 0: {
            result = NxrPackOcclusionNormal(float3(a, b, c));
            break;
        }
        case 46: return float3(a, b, c);
        case 48: {
            const uint view = uint(a);
            const device NxrClosureImage& map = images[uint(root[0].y) + view];
            constant float4* transform = root + uint(root[0].z) + 2u * view;
            const float2 uv = NxrTextureUv(uv01, uv23, transform[0], transform[1]);
            result = map.image.sample(map.filter, uv)[uint(b)];
            break;
        }
        case 58: case 59: case 60: case 61: case 62: {
            /*
             * Graph coordinates already include the authored mapping.
             * Sample level zero without implicit derivatives in a varying lobe.
             */
            const device NxrClosureImage& map = images[uint(root[0].y) + uint(a)];
            if ((flags & (63u | 512u)) == (58u | 512u)) {
                result = NxrIesIntensity(map.image, b, c);
                break;
            }
            /*
             * The flagged green read selects a curve. Choose the endpoint
             * record before sampling so exterior fragments also fetch once.
             */
            const bool curve = (flags & (63u | 512u)) == (59u | 512u);
            const float outside = b - saturate(b);
            float2 position = float2(b, c);
            if (curve) {
                const float column = outside == 0.0f ? b * 256.0f : 2.0f * c + float(b > 1.0f);
                position = float2((column + 0.5f) / 257.0f, outside == 0.0f ? 0.25f : 0.75f);
            }
            const float4 texel = map.image.sample(map.filter, position, level(0.0f));
            if (curve) {
                result = outside == 0.0f ? texel[uint(c)]
                    : texel.x + outside * ((texel.y + texel.z / 2048.0f) * exp2(texel.w));
                lanes[flags >> 10u] = result;
                continue;
            }
            if ((flags & 63u) == 62u) {
                // Both UV operands have been consumed. Their lanes may be reused by this read.
                const uint first = flags >> 10u;
                lanes[first] = texel.x;
                lanes[first + 1u] = texel.y;
                lanes[first + 2u] = texel.z;
                lanes[first + 3u] = texel.w;
                continue;
            }
            result = texel[(flags & 63u) - 58u];
            break;
        }
        case 52: {
            if (flags & 512u) {
                if ((flags >> 10u) == 0u) {
                    castOrigin = float3(a, b, c);
                } else {
                    castDirection = float3(a, b, c);
                }
                continue;
            }
            const uint view = uint(a);
            const device NxrClosureImage& map = images[uint(root[0].y) + view];
            constant float4* projection = root + uint(root[0].z) + 2u * view;
            result = NxrClosureCast(map.image, projection, hitFields, cameraPosition,
                                    castOrigin, castDirection, b, uint(c));
            break;
        }
        case 63: {
            /*
             * A relocated depth view uses the existing closure table. Its transform rows
             * carry the camera projection, independent of the material UV coordinates.
             */
            const uint view = uint(a);
            const device NxrClosureImage& map = images[uint(root[0].y) + view];
            constant float4* projection = root + uint(root[0].z) + 2u * view;
            result = NxrClosureVisibility(map.image, projection, cameraPosition, hitFields, b, uint(c));
            break;
        }
        default: return float3(0.0f);
        }
        if (flags & 512u) {
            result = saturate(result);
        }
        lanes[flags >> 10u] = result;
    }
    return float3(result);
}

/*
 * A shared prefix may feed several leaves. Independent programs reuse its
 * registers only when there is no prefix. Evaluate the weight, four gains
 * and signed normal through one call site. Inlining the entire SVM for every
 * socket makes cold pipeline creation expensive, even for unused channels.
 */
float NxrApplyClosure(constant float4* root, const device NxrClosureImage* images,
                      uint index, float4 entry, float4 uv01, float4 uv23, bool hasResponse,
                      float3 normal, float3 geometricNormal, float3 view, bool front,
                      bool facing, float travel, float3 cameraPosition, NxrGeometryFrame hitFields,
                      thread float* lanes, thread float4& base, thread float4& channels,
                      thread float3& lightTint, thread float3& candidate) {
    constant float4* terms = root + uint(entry.x) + 64u;
    const uint first = index == 0u && root[0].w > 0.0f ? 0u : (entry.w == 0.0f ? 2u : 1u);
    const uint end = hasResponse ? (terms[2].w > 0.0f ? 7u : 6u) : 2u;
    float weight = entry.y;
    /*
     * Slot 0 runs the shared prefix once. Slot 1 selects the weight. Slots
     * 2..5 read the gains. Slot 6 is present only for a linked normal.
     */
#pragma clang loop unroll(disable)
    for (uint stage = first; stage < end; ++stage) {
        const bool gain = stage >= 2u && stage < 6u;
        constant float4* rows = gain ? terms + 3u * (stage - 2u) : terms;
        constant float4* code = root;
        uint count = 0u;
        float3 value = float3(0.0f);
        if (gain && rows[0].w == 0.0f) {
            continue;
        }
        if (stage == 0u) {
            code = root + 1u + uint(root[0].x);
            count = uint(root[0].w);
        } else if (stage == 1u) {
            if (entry.w <= 0.0f) {
                if (entry.w == -1.0f) {
                    weight = lanes[uint(entry.z)];
                }
                continue;
            }
            code = root + uint(entry.z);
            count = uint(entry.w);
        } else if (stage == 6u) {
            code = terms + 12;
            count = uint(terms[2].w);
        } else if (rows[0].w == -0.375f) {
            const uint3 slots = uint3(rows[0].xyz);
            value = float3(lanes[slots.x], lanes[slots.y], lanes[slots.z]);
        } else if (rows[0].w == -0.25f) {
            code = rows + uint(rows[0].x);
            count = uint(rows[0].y);
        } else {
            value = NxrAngularTint(rows, normal, view, facing, travel, cameraPosition, hitFields);
        }
        /*
         * Only gain programs see the mapped normal. The weight and final
         * linked normal read the original hit, before the caller updates it.
         */
        if (count != 0u) {
            const float cosine = abs(dot(gain ? normal : geometricNormal, view));
            value = NxrClosureSignal(root, images, uv01, uv23, code, count, cosine,
                gain ? facing : front, travel, cameraPosition, hitFields, lanes);
        }
        if (gain && (rows[0].w == -0.375f || rows[0].w == -0.25f) && rows[1].w != 0.0f) {
            value = mix(rows[1].xyz, rows[2].xyz, rows[1].w > 0.0f ? saturate(value.x) : value.x);
        }
        switch (stage) {
        case 1u: weight = value.x; break;
        case 2u: base.rgb *= value; break;
        case 3u: lightTint = value; break;
        case 4u: channels.g *= value.x; break;
        case 5u: channels.b *= value.x; break;
        case 6u: candidate = value; break;
        }
    }
    return weight;
}
)msl";
}

}  // namespace XOS::Nerion::Detail

#endif
