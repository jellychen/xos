/**
 * @file composite-opt.cc
 * @brief Selects a safe ISA-specific implementation with a portable fallback.
 */

#include "composite-opt.h"

namespace XOS::Picasso::Detail {

/**
 * @brief Selects the best available blend implementation for this build and host.
 * @return A pointer to an instruction-safe blend kernel.
 */
BlendKernel SelectBlendKernel() noexcept {
#if defined(XOS_PICASSO_CAN_AVX2)
    /*
     * The compiler runtime checks the CPU feature and OS support for saving YMM state.
     */
    if (__builtin_cpu_supports("avx2")) {
        return BlendAvx2;
    }
#endif
#if defined(XOS_PICASSO_CAN_SSE2)
    return BlendSse2;
#elif defined(XOS_PICASSO_CAN_NEON)
    return BlendNeon;
#elif defined(XOS_PICASSO_CAN_WASM)
    return BlendWasm;
#else
    return BlendScalar;
#endif
}

/**
 * @brief Selects a ImportRgba implementation at the best available instruction level.
 * @return Function safe for this processor and operating system.
 */
RgbaImportKernel SelectRgbaImportKernel() noexcept {
#if defined(XOS_PICASSO_CAN_AVX2)
    if (__builtin_cpu_supports("avx2")) {
        return ImportRgbaAvx2;
    }
#endif
#if defined(XOS_PICASSO_CAN_NEON)
    return ImportRgbaNeon;
#elif defined(XOS_PICASSO_CAN_SSE2)
    return ImportRgbaSse2;
#elif defined(XOS_PICASSO_CAN_WASM)
    return ImportRgbaWasm;
#else
    return ImportRgbaScalar;
#endif
}

/**
 * @brief Selects a BlendImage implementation at the best available instruction level.
 * @return Function safe for this processor and operating system.
 */
ImageBlendKernel SelectImageBlendKernel() noexcept {
#if defined(XOS_PICASSO_CAN_AVX2)
    if (__builtin_cpu_supports("avx2")) {
        return BlendImageAvx2;
    }
#endif
#if defined(XOS_PICASSO_CAN_NEON)
    return BlendImageNeon;
#elif defined(XOS_PICASSO_CAN_SSE2)
    return BlendImageSse2;
#elif defined(XOS_PICASSO_CAN_WASM)
    return BlendImageWasm;
#else
    return BlendImageScalar;
#endif
}

}
