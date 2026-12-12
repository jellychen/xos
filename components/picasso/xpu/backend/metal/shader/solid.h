/**
 * @file solid.h
 * @brief Metal strip expansion and premultiplied fragment shading.
 */

#ifndef XOS_PICASSO_XPU_BACKEND_METAL_SHADER_SOLID_H
#define XOS_PICASSO_XPU_BACKEND_METAL_SHADER_SOLID_H

namespace XOS::Picasso::Xpu::Detail {

/**
 * @brief Scalar fields preserve the CPU stride without vector padding.
 */
inline constexpr char kMetalSolid[] = R"msl(
#include <metal_stdlib>
using namespace metal;

struct Varying {
    float4 position [[position]];
    half4 color;
    float2 texel;
};

vertex Varying Expand(const device uint* bands [[buffer(0)]],
                      constant uint& count [[buffer(1)]],
                      uint id [[instance_id]], uint corner [[vertex_id]]) {
    const device uint* band = bands + 10 * (count ? id % count : id);
    float2 point(as_type<float>(band[corner]), as_type<float>(band[4 + corner]));
    uint color = band[8];
    if (count) {
        const device uint* placement = bands + 10 * count + 3 * (id / count);
        point += float2(as_type<float>(placement[0]), as_type<float>(placement[1]));
        color = placement[2];
    }
    return {float4(point, 0, 1), half4(unpack_unorm4x8_to_float(color).bgra) *
            half(unpack_unorm4x8_to_float(band[9])[corner]), float2(0)};
}

fragment half4 Shade(Varying input [[stage_in]]) {
    return input.color;
}

vertex Varying Place(const device uint* items [[buffer(0)]],
                     constant float* bounds [[buffer(1)]],
                     uint id [[instance_id]], uint corner [[vertex_id]]) {
    const device uint* item = items + 3 * id;
    float2 uv(corner & 1, corner >> 1);
    float2 point = float2(bounds[0], bounds[1]) + uv * float2(bounds[2], bounds[3]);
    point += float2(as_type<float>(item[0]), as_type<float>(item[1]));
    return {float4(point, 0, 1), half4(unpack_unorm4x8_to_float(item[2]).bgra),
            uv * float2(bounds[4], bounds[5])};
}

fragment half4 Cover(Varying input [[stage_in]], texture2d<half, access::read> mask [[texture(0)]]) {
    return input.color * mask.read(uint2(input.texel)).a;
}
)msl";

}

#endif
