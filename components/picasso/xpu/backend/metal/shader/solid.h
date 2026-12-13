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
    uint color [[flat]];
    float coverage;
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
    return {float4(point, 0, 1), color, float((band[9] >> (corner * 8)) & 255u), float2(0)};
}

/**
 * @brief Extract premultiplied channels without a normalized round trip.
 * @param packed Native ARGB word.
 * @return Integer RGBA components.
 */
uint4 Channels(uint packed) {
    return uint4(as_type<uchar4>(packed).bgra);
}

/**
 * @brief Reproduce the raster compositor's nearest-byte multiplication.
 * @param pixel Premultiplied RGBA bytes.
 * @param weight Coverage or transmittance in units of 1/255.
 * @return Scaled RGBA bytes.
 */
uint4 Modulate(uint4 pixel, uint weight) {
    return (pixel * weight + 127u) / 255u;
}

/**
 * @brief Write a replacement or a coverage mask without reading the destination.
 * @param input Solid color and interpolated winding coverage.
 * @return Source for a normalized attachment.
 */
fragment half4 Shade(Varying input [[stage_in]]) {
    return half4(Modulate(Channels(input.color), uint(round(input.coverage)))) / 255.0h;
}

/**
 * @brief Read one native pixel from a cropped upload.
 * @param input Device fragment position.
 * @param pixels Tightly packed source rows.
 * @param layout Source origin and extent.
 * @return Integer RGBA components.
 */
uint4 ReadPixel(Varying input, const device uint* pixels, constant int4& layout) {
    int2 p = int2(input.position.xy) - layout.xy;
    if (any(p < 0) || any(p >= layout.zw)) {
        discard_fragment();
    }
    return Channels(pixels[uint(p.y) * uint(layout.z) + uint(p.x)]);
}

/**
 * @brief Resolve a sampled source before fixed-function blending or replacement.
 * @param input Device position, tint and coverage.
 * @param pixels Tightly packed image.
 * @param layout Image origin and extent.
 * @param mode Alpha mask flag, separate clip flag and mask opacity.
 * @return Premultiplied source after masking.
 */
fragment half4 SampleSource(Varying input [[stage_in]],
                            const device uint* pixels [[buffer(0)]],
                            constant int4& layout [[buffer(1)]],
                            constant uint* mode [[buffer(2)]]) {
    uint4 value = ReadPixel(input, pixels, layout);
    uint coverage = uint(round(input.coverage));
    if (mode[0]) {
        value = Modulate(Channels(input.color), (value.a * mode[2] + 127u) / 255u);
    } else {
        coverage = (coverage * (input.color >> 24) + 127u) / 255u;
    }
    return half4(Modulate(value, coverage)) / 255.0h;
}

#ifdef XOS_PICASSO_FETCH
/**
 * @brief Blend premultiplied bytes directly against tile-local attachment data.
 * @param source Covered source channels.
 * @param destination Previous normalized pixel.
 * @param clip Independent clip coverage applied after the operator.
 * @return Quantized result in attachment order.
 */
half4 SourceOver(uint4 source, half4 destination, uint clip = 255u) {
    uint4 before = uint4(round(float4(destination) * 255.0f));
    uint4 result = source + Modulate(before, 255u - source.a);
    if (clip != 255u) {
        result = Modulate(result, clip) + Modulate(before, 255u - clip);
    }
    return half4(result) / 255.0h;
}

/**
 * @brief Blend a solid strip with integer rounding at both multiplication stages.
 * @param input Solid tint and interpolated coverage.
 * @param destination Prior attachment value in painter order.
 * @return Composed attachment value.
 */
fragment half4 ShadeOver(Varying input [[stage_in]], half4 destination [[color(0)]]) {
    uint4 source = Modulate(Channels(input.color), uint(round(input.coverage)));
    return SourceOver(source, destination);
}

/**
 * @brief Composite image samples with independent opacity, mask and clip.
 * @param input Device position, tint and coverage.
 * @param pixels Tightly packed source rows.
 * @param layout Source origin and extent.
 * @param mode Alpha mask flag, separate clip flag and mask opacity.
 * @param destination Prior normalized attachment value.
 * @return Composed attachment value.
 */
fragment half4 SampleOver(Varying input [[stage_in]],
                          const device uint* pixels [[buffer(0)]],
                          constant int4& layout [[buffer(1)]],
                          constant uint* mode [[buffer(2)]],
                          half4 destination [[color(0)]]) {
    uint4 value = ReadPixel(input, pixels, layout);
    uint coverage = uint(round(input.coverage));
    if (mode[0]) {
        value = Modulate(Channels(input.color), (value.a * mode[2] + 127u) / 255u);
    }
    if (mode[1]) {
        return SourceOver(value, destination, coverage);
    }
    uint weight = (coverage * (input.color >> 24) + 127u) / 255u;
    return SourceOver(Modulate(value, weight), destination);
}
#endif

vertex Varying Place(const device uint* items [[buffer(0)]],
                     constant float* bounds [[buffer(1)]],
                     uint id [[instance_id]], uint corner [[vertex_id]]) {
    const device uint* item = items + 3 * id;
    float2 uv(corner & 1, corner >> 1);
    float2 point = float2(bounds[0], bounds[1]) + uv * float2(bounds[2], bounds[3]);
    point += float2(as_type<float>(item[0]), as_type<float>(item[1]));
    return {float4(point, 0, 1), item[2], 255.0f,
            uv * float2(bounds[4], bounds[5])};
}

/**
 * @brief Apply the cached alpha of an integer-translated mesh.
 * @param input Placement tint and texel position.
 * @param mask Mesh coverage attachment.
 * @return Premultiplied source for fixed-function blending.
 */
fragment half4 Cover(Varying input [[stage_in]], texture2d<half, access::read> mask [[texture(0)]]) {
    uint weight = uint(round(float(mask.read(uint2(input.texel)).a) * 255.0f));
    return half4(Modulate(Channels(input.color), weight)) / 255.0h;
}

#ifdef XOS_PICASSO_FETCH
/**
 * @brief Composite cached coverage against the current tile.
 * @param input Placement tint and texel position.
 * @param mask Mesh coverage attachment.
 * @param destination Prior attachment value.
 * @return Composed attachment value.
 */
fragment half4 CoverOver(Varying input [[stage_in]],
                         texture2d<half, access::read> mask [[texture(0)]],
                         half4 destination [[color(0)]]) {
    uint weight = uint(round(float(mask.read(uint2(input.texel)).a) * 255.0f));
    return SourceOver(Modulate(Channels(input.color), weight), destination);
}
#endif
)msl";

}

#endif
