/**
 * @file composite-opt.h
 * @brief Interface and compile-time availability for SIMD compositing kernels.
 */

#ifndef XOS_PICASSO_OPT_COMPOSITE_OPT_H
#define XOS_PICASSO_OPT_COMPOSITE_OPT_H

#include "../core/composite.h"
#include "../images/pixel-import.h"

/*
 * SSE2 is part of the x64 baseline. A 32-bit x86 toolchain may explicitly
 * declare an SSE2 baseline. AVX2 is isolated to a function on GCC and Clang.
 */
#if defined(XOS_PICASSO_SSE2) && \
    (defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2))
#define XOS_PICASSO_CAN_SSE2
#endif

#if defined(XOS_PICASSO_AVX2) && (defined(__x86_64__) || defined(__i386__)) && \
    (defined(__clang__) || defined(__GNUC__)) && !defined(_MSC_VER)
#define XOS_PICASSO_CAN_AVX2
#endif

/*
 * Toolchains define NEON when the target ABI guarantees these instructions.
 */
#if defined(XOS_PICASSO_NEON) && (defined(__ARM_NEON) || defined(__ARM_NEON__))
#define XOS_PICASSO_CAN_NEON
#endif

#if defined(XOS_PICASSO_WASM) && defined(__wasm_simd128__)
#define XOS_PICASSO_CAN_WASM
#endif

namespace XOS::Picasso::Detail {

/**
 * @brief Signature shared by scalar and ISA-specific premultiplied source-over kernels.
 */
using BlendKernel = decltype(&BlendScalar);

/**
 * @brief Chooses a kernel usable by the current processor and operating system.
 * @return The selected kernel or the portable implementation.
 */
[[nodiscard]] BlendKernel SelectBlendKernel() noexcept;

/**
 * @brief Kernel types for varying image input and native RGBA import.
 */
using ImageBlendKernel = decltype(&BlendImageScalar);
using RgbaImportKernel = decltype(&ImportRgbaScalar);

/**
 * @brief Resolves the supported varying-source image blend kernel.
 * @return Function safe for the current processor and host.
 */
[[nodiscard]] ImageBlendKernel SelectImageBlendKernel() noexcept;

/**
 * @brief Resolves the supported straight RGBA import kernel.
 * @return Function safe for the current processor and host.
 */
[[nodiscard]] RgbaImportKernel SelectRgbaImportKernel() noexcept;

#if defined(XOS_PICASSO_CAN_SSE2)
/**
 * @brief Blends a constant source using SSE2 integer arithmetic.
 * @param destination Contiguous premultiplied ARGB destination words.
 * @param color Premultiplied ARGB source.
 */
void BlendSse2(std::span<std::uint32_t> destination, std::uint32_t color) noexcept;

/**
 * @brief Composites a varying premultiplied source using SSE2.
 * @param destination Destination pixel span.
 * @param source Equal-sized source pixel span.
 */
void BlendImageSse2(
    std::span<std::uint32_t>       destination,
    std::span<const std::uint32_t> source) noexcept;

/**
 * @brief Converts straight RGBA pixels to native premultiplied words using SSE2.
 * @param rgba Four input bytes per pixel.
 * @param pixels Matching destination pixel span.
 */
void ImportRgbaSse2(std::span<const std::uint8_t> rgba, std::span<std::uint32_t> pixels) noexcept;
#endif

#if defined(XOS_PICASSO_CAN_AVX2)
/**
 * @brief Blends a constant source using AVX2 integer arithmetic.
 * @param destination Contiguous premultiplied ARGB destination words.
 * @param color Premultiplied ARGB source.
 */
void BlendAvx2(std::span<std::uint32_t> destination, std::uint32_t color) noexcept;

/**
 * @brief Composites a varying premultiplied source using Avx2.
 * @param destination Destination pixels.
 * @param source Equal-sized source pixels.
 */
void BlendImageAvx2(
    std::span<std::uint32_t>       destination,
    std::span<const std::uint32_t> source) noexcept;

/**
 * @brief Imports straight RGBA pixels using Avx2.
 * @param rgba Four straight input bytes per pixel.
 * @param pixels Matching output pixels.
 */
void ImportRgbaAvx2(std::span<const std::uint8_t> rgba, std::span<std::uint32_t> pixels) noexcept;
#endif

#if defined(XOS_PICASSO_CAN_NEON)
/**
 * @brief Blends a constant source using Arm NEON integer arithmetic.
 * @param destination Contiguous premultiplied ARGB destination words.
 * @param color Premultiplied ARGB source.
 */
void BlendNeon(std::span<std::uint32_t> destination, std::uint32_t color) noexcept;

/**
 * @brief Composites a varying premultiplied source using NEON.
 * @param destination Destination pixel span.
 * @param source Equal-sized source pixel span.
 */
void BlendImageNeon(
    std::span<std::uint32_t>       destination,
    std::span<const std::uint32_t> source) noexcept;

/**
 * @brief Converts straight RGBA pixels to native premultiplied words using NEON.
 * @param rgba Four input bytes per pixel.
 * @param pixels Matching destination pixel span.
 */
void ImportRgbaNeon(std::span<const std::uint8_t> rgba, std::span<std::uint32_t> pixels) noexcept;
#endif

#if defined(XOS_PICASSO_CAN_WASM)
/**
 * @brief Blends a constant source using WebAssembly SIMD128.
 * @param destination Contiguous premultiplied ARGB destination words.
 * @param color Premultiplied ARGB source.
 */
void BlendWasm(std::span<std::uint32_t> destination, std::uint32_t color) noexcept;

/**
 * @brief Composites a varying premultiplied source using Wasm.
 * @param destination Destination pixels.
 * @param source Equal-sized source pixels.
 */
void BlendImageWasm(
    std::span<std::uint32_t>       destination,
    std::span<const std::uint32_t> source) noexcept;

/**
 * @brief Imports straight RGBA pixels using Wasm.
 * @param rgba Four straight input bytes per pixel.
 * @param pixels Matching output pixels.
 */
void ImportRgbaWasm(std::span<const std::uint8_t> rgba, std::span<std::uint32_t> pixels) noexcept;
#endif

}

#endif
