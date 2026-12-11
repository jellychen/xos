/**
 * @file composite-wasm.cc
 * @brief WebAssembly SIMD128 solid-source ARGB compositing.
 */

#include "composite-opt.h"
#include "../images/pixel-import.h"

#if defined(XOS_PICASSO_CAN_WASM)

#include <wasm_simd128.h>

#include <bit>

namespace XOS::Picasso::Detail {

namespace {

/**
 * @brief Scales eight widened channels with exact 8-bit alpha rounding.
 * @param channels Widened destination lanes.
 * @param factor Replicated inverse alpha.
 * @return Rounded destination lanes.
 */
v128_t ScaleChannels(v128_t channels, v128_t factor) noexcept {
    const auto product = wasm_i16x8_add(wasm_i16x8_mul(channels, factor), wasm_i16x8_splat(128));
    return wasm_u16x8_shr(wasm_i16x8_add(product, wasm_u16x8_shr(product, 8)), 8);
}

}

/**
 * @brief Composites four packed pixels at a time with a portable tail.
 * @param destination Contiguous premultiplied ARGB destination.
 * @param color Premultiplied solid source.
 */
void BlendWasm(std::span<std::uint32_t> destination, std::uint32_t color) noexcept {
    /*
     * WebAssembly memory is little-endian and permits unaligned vector access.
     */
    const auto  source = wasm_i32x4_splat(std::bit_cast<std::int32_t>(color));
    const auto  factor = wasm_i16x8_splat(static_cast<std::int16_t>(255 - (color >> 24)));
    std::size_t index  = 0;
    for (; destination.size() - index >= 4; index += 4) {
        auto*      pixels = destination.data() + index;
        const auto bytes  = wasm_v128_load(pixels);
        const auto low    = ScaleChannels(wasm_u16x8_extend_low_u8x16(bytes), factor);
        const auto high   = ScaleChannels(wasm_u16x8_extend_high_u8x16(bytes), factor);
        wasm_v128_store(pixels, wasm_i8x16_add(source, wasm_u8x16_narrow_i16x8(low, high)));
    }
    BlendScalar(destination.subspan(index), color);
}

/**
 * @brief Blends four image pixels using separate per-pixel inverse alpha values.
 * @param destination Premultiplied writable pixels.
 * @param source Premultiplied image source.
 */
void BlendImageWasm(
    std::span<std::uint32_t>       destination,
    std::span<const std::uint32_t> source) noexcept {
    std::size_t index = 0;
    for (; destination.size() - index >= 4; index += 4) {
        auto*      target = destination.data() + index;
        const auto over   = wasm_v128_load(source.data() + index);
        const auto under  = wasm_v128_load(target);
        const auto alpha =
            wasm_i8x16_shuffle(over, over, 3, 3, 3, 3, 7, 7, 7, 7, 11, 11, 11, 11, 15, 15, 15, 15);
        const auto inverse = wasm_v128_not(alpha);
        const auto low =
            ScaleChannels(wasm_u16x8_extend_low_u8x16(under), wasm_u16x8_extend_low_u8x16(inverse));
        const auto high = ScaleChannels(
            wasm_u16x8_extend_high_u8x16(under), wasm_u16x8_extend_high_u8x16(inverse));
        wasm_v128_store(target, wasm_i8x16_add(over, wasm_u8x16_narrow_i16x8(low, high)));
    }
    BlendImageScalar(destination.subspan(index), source.subspan(index));
}

/**
 * @brief Converts four straight RGBA pixels to native premultiplied pixels at a time.
 * @param rgba Four input bytes per pixel.
 * @param pixels Corresponding output words.
 */
void ImportRgbaWasm(std::span<const std::uint8_t> rgba, std::span<std::uint32_t> pixels) noexcept {
    const auto  alphaMask = wasm_i32x4_splat(std::bit_cast<std::int32_t>(0xff000000u));
    std::size_t index     = 0;
    for (; pixels.size() - index >= 4; index += 4) {
        const auto input = wasm_v128_load(rgba.data() + index * 4);
        const auto bgra =
            wasm_i8x16_shuffle(input, input, 2, 1, 0, 3, 6, 5, 4, 7, 10, 9, 8, 11, 14, 13, 12, 15);
        const auto alpha = wasm_i8x16_shuffle(
            input, input, 3, 3, 3, 3, 7, 7, 7, 7, 11, 11, 11, 11, 15, 15, 15, 15);
        const auto low =
            ScaleChannels(wasm_u16x8_extend_low_u8x16(bgra), wasm_u16x8_extend_low_u8x16(alpha));
        const auto high =
            ScaleChannels(wasm_u16x8_extend_high_u8x16(bgra), wasm_u16x8_extend_high_u8x16(alpha));
        const auto result =
            wasm_v128_bitselect(input, wasm_u8x16_narrow_i16x8(low, high), alphaMask);
        wasm_v128_store(pixels.data() + index, result);
    }
    ImportRgbaScalar(rgba.subspan(index * 4), pixels.subspan(index));
}

}

#endif
