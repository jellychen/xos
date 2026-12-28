/**
 * @file features.h
 * @brief Detects optional AMD64 instructions before publishing a native entry.
 */

#ifndef XOS_ASM_ARCH_X86_64_FEATURES_H
#define XOS_ASM_ARCH_X86_64_FEATURES_H

#if defined(_M_X64)
#include <intrin.h>
#elif defined(__x86_64__) && defined(__GNUC__)
#include <cpuid.h>
#endif

namespace XOS::ASM::Detail::Amd64 {

/**
 * @brief CPUID leaf one ECX bits for instructions selected by the scalar emitter.
 */
constexpr unsigned kPopcnt = 1u << 23;
constexpr unsigned kFma    = 1u << 12;

/**
 * @brief Reads hardware features and checks operating system support for AVX state.
 * @return Usable ECX flags, or zero when compiling for another architecture.
 */
[[nodiscard]] inline unsigned DetectFeatures() noexcept {
#if defined(_M_X64) || (defined(__x86_64__) && defined(__GNUC__))
    /*
     * CPUID leaf one is mandatory on AMD64. Avoid a dependency on
     * compiler runtime feature tables in statically linked guests.
     */
#if defined(_M_X64)
    int registers[4]{};
    __cpuid(registers, 1);
    const auto flags = static_cast<unsigned>(registers[2]);
#else
    unsigned a, b, flags, d;
    __cpuid(1, a, b, flags, d);
#endif

    /*
     * XGETBV is legal only with OSXSAVE enabled. FMA additionally
     * requires AVX and preservation of both XMM and YMM state.
     */
    constexpr unsigned kRequired = kFma | (1u << 27) | (1u << 28);
    if ((flags & kRequired) == kRequired) {
#if defined(_M_X64)
        const auto state = _xgetbv(0);
#else
        unsigned state;
        __asm__ volatile("xgetbv" : "=a"(state), "=d"(d) : "c"(0));
#endif
        if ((state & 6) == 6) {
            return flags;
        }
    }
    return flags & ~kFma;
#else
    return 0;
#endif
}

/**
 * @brief Tests a cached hardware and operating system capability.
 * @param feature Single instruction feature mask.
 * @return True if this process can execute the requested instruction.
 */
[[nodiscard]] inline bool Supports(unsigned feature) noexcept {
    static const unsigned kAvailable = DetectFeatures();
    return (kAvailable & feature) != 0;
}

}

#endif
