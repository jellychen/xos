/**
 * @file simd.h
 * @brief Selects optional intrinsics shared by luminance conversion and binarization.
 */

#ifndef NXR_COMPONENTS_BARCODE_SIMD_H
#define NXR_COMPONENTS_BARCODE_SIMD_H

/*
 * Use the scalar implementation when the target or its compiler lacks the matching intrinsics.
 * Check WebAssembly first because Emscripten can also advertise emulated x86 instructions.
 */
#if !defined(XOS_BARCODE_DISABLE_SIMD)
#if defined(__wasm_simd128__) && __has_include(<wasm_simd128.h>)
#include <wasm_simd128.h>
#define NXR_BARCODE_WASM_SIMD 1
#elif defined(_MSC_VER) && !defined(__clang__) && (defined(_M_ARM64) || defined(_M_ARM64EC)) && \
    __has_include(<arm64_neon.h>)
#include <arm64_neon.h>
#define NXR_BARCODE_NEON 1
#elif (defined(__ARM_NEON) || defined(_M_ARM64) || defined(_M_ARM64EC)) && __has_include(<arm_neon.h>)
#include <arm_neon.h>
#define NXR_BARCODE_NEON 1
#elif (defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)) && \
    __has_include(<emmintrin.h>)
#include <emmintrin.h>
#define NXR_BARCODE_SSE2 1
#endif
#endif

#endif  // NXR_COMPONENTS_BARCODE_SIMD_H
