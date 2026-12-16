/**
 * @file cpu.h
 * @brief Compile private instruction paths without raising the minimum ISA of the library.
 */

#ifndef STRATA_FS_CPU_H
#define STRATA_FS_CPU_H

#if !defined(STRATA_NO_SIMD)

#if (defined(__ARM_NEON) || defined(_M_ARM64)) && !defined(STRATA_NO_NEON)
#define STRATA_CPU_NEON 1
#endif

#if defined(__ARM_FEATURE_CRC32) && !defined(__ARM_BIG_ENDIAN) && !defined(STRATA_NO_CRC32)
#define STRATA_CPU_ARM_CRC 1
#endif

#if !defined(_M_ARM64EC) && \
    (defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86))
#if defined(_MSC_VER)
#include <intrin.h>
#elif defined(_WIN32)
#include <cpuid.h>
#include <immintrin.h>
#endif

#if defined(__clang__) || defined(__GNUC__)
#define STRATA_TARGET_CPU(name) __attribute__((target(name)))
#else
#define STRATA_TARGET_CPU(name) __declspec(noinline)
#endif

#if !defined(STRATA_NO_SSE2) && \
    (defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2))
#define STRATA_CPU_SSE2 1
#endif

namespace XOS::Strata::Detail {

#ifndef STRATA_NO_AVX2
#define STRATA_CPU_AVX2 1

#if defined(_WIN32) && !defined(_MSC_VER)
/**
 * @brief Query Windows XMM and YMM state after verifying OSXSAVE support.
 * @return True when both register classes are preserved.
 */
STRATA_TARGET_CPU("xsave") inline bool VectorStateEnabled() noexcept {
    return (_xgetbv(0) & 6) == 6;
}
#endif

/**
 * @brief Check both CPU support and the operating system's vector state.
 * @return True when AVX2 instructions are safe in this process.
 */
inline bool UseAvx2() noexcept {
#if defined(_MSC_VER)
    static const bool enabled = [] {
        int regs[4]{};
        __cpuid(regs, 0);
        if (regs[0] < 7) {
            return false;
        }
        __cpuid(regs, 1);
        constexpr unsigned required = (1U << 27) | (1U << 28);
        if ((regs[2] & required) != required || (_xgetbv(0) & 6) != 6) {
            return false;
        }
        __cpuidex(regs, 7, 0);
        return (regs[1] & (1 << 5)) != 0;
    }();
    return enabled;
#elif defined(_WIN32)
    static const bool enabled = [] {
        unsigned           a, b, c, d;
        constexpr unsigned required = (1U << 27) | (1U << 28);
        return __get_cpuid(1, &a, &b, &c, &d) && (c & required) == required &&
               VectorStateEnabled() && __get_cpuid_count(7, 0, &a, &b, &c, &d) && (b & (1U << 5));
    }();
    return enabled;
#else
    return __builtin_cpu_supports("avx2");
#endif
}
#endif

#ifndef STRATA_NO_CRC32
#define STRATA_CPU_X86_CRC 1

/**
 * @brief Detect the independent CRC32C extension on x86.
 * @return True only when SSE4.2 is available.
 */
inline bool UseX86Crc() noexcept {
#if defined(_MSC_VER)
    static const bool enabled = [] {
        int regs[4]{};
        __cpuid(regs, 1);
        return (regs[2] & (1 << 20)) != 0;
    }();
    return enabled;
#elif defined(_WIN32)
    static const bool enabled = [] {
        unsigned a, b, c, d;
        return __get_cpuid(1, &a, &b, &c, &d) && (c & (1U << 20));
    }();
    return enabled;
#else
    return __builtin_cpu_supports("sse4.2");
#endif
}
#endif

}
#endif
#endif

#endif
