/**
 * @file composite-opt.cc
 * @brief Selects a safe ISA-specific implementation with a portable fallback.
 */

#include "composite-opt.h"

#if defined(XOS_PICASSO_CAN_AVX2)
#include <cpuid.h>
#include <immintrin.h>
#endif

namespace XOS::Picasso::Detail {

#if defined(XOS_PICASSO_CAN_AVX2)
namespace {

/**
 * @brief Reads the enabled register state after the OS has confirmed XSAVE support.
 * @return Whether context switches preserve both XMM and the upper halves of YMM.
 */
__attribute__((target("xsave"))) bool HasYmmState() noexcept {
    constexpr unsigned kXmmAndYmm = (1u << 1) | (1u << 2);
    return (_xgetbv(0) & kXmmAndYmm) == kXmmAndYmm;
}

/**
 * @brief Checks AVX2 independently of the compiler runtime's optional CPU feature table.
 * @return True only when both the processor and the current OS permit AVX2 instructions.
 */
bool DetectAvx2() noexcept {
    /*
     * Leaf seven identifies AVX2. Check the basic leaf range first, including on
     * 32-bit processors where CPUID itself can be absent.
     */
    if (__get_cpuid_max(0, nullptr) < 7) {
        return false;
    }

    /*
     * Leaf one must allow XGETBV before the dispatcher can read XCR0.
     */
    unsigned           eax, ebx, ecx, edx;
    constexpr unsigned kRequired = bit_XSAVE | bit_OSXSAVE | bit_AVX;
    __cpuid_count(1, 0, eax, ebx, ecx, edx);
    if ((ecx & kRequired) != kRequired) {
        return false;
    }
    __cpuid_count(7, 0, eax, ebx, ecx, edx);
    return (ebx & bit_AVX2) != 0 && HasYmmState();
}

/**
 * @brief Shares one capability probe across blend and import kernel selection.
 * @return Whether the isolated AVX2 implementations may run.
 */
bool SupportsAvx2() noexcept {
    static const bool supported = DetectAvx2();
    return supported;
}

}
#endif

/**
 * @brief Selects the best available blend implementation for this build and host.
 * @return A pointer to an instruction-safe blend kernel.
 */
BlendKernel SelectBlendKernel() noexcept {
#if defined(XOS_PICASSO_CAN_AVX2)
    if (SupportsAvx2()) {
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
    if (SupportsAvx2()) {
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
    if (SupportsAvx2()) {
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
