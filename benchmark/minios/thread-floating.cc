/**
 * @file thread-floating.cc
 * @brief Checks native floating input bits without relying on floating-point hardware.
 */

#include "thread-timing.h"

#include "user/include/errno.h"
#include "user/include/stdio.h"
#include "user/include/string.h"

namespace {

/**
 * @brief Checks binary32 and binary64 destination bits and the unconsumed delimiter.
 * @param text Input ending at a terminator or exclamation mark.
 * @param single Expected native float encoding.
 * @param wide Expected native double encoding.
 */
void Check(const char* text, uint32_t single, uint64_t wide) noexcept {
    float  small;
    double large;
    int    first = -1;
    int    last  = -1;
    if (sscanf(text, "%g%n", &small, &first) != 1 || sscanf(text, "%lA%n", &large, &last) != 1 ||
        first != last || first < 1 || (text[first] && text[first] != '!') ||
        memcmp(&small, &single, sizeof(single)) || memcmp(&large, &wide, sizeof(wide))) {
        _exit(212);
    }
}

/**
 * @brief Validates the significand, sign and exponent independently of ABI padding.
 * @param text Numeric string with a complete exponent if present.
 * @param high Most significant 64 bits or the extended sign and exponent field.
 * @param low Least significant 64 bits of the result.
 */
void Extended(const char* text, uint64_t high, uint64_t low) noexcept {
    /*
     * General-register-only builds can pass an aligned pointer even when
     * the compiler disallows a local extended-precision scalar.
     */
    alignas(long double) unsigned char bytes[sizeof(long double)];
    int                                count = 0;
    if (sscanf(text, "%Lf%n", reinterpret_cast<long double*>(bytes), &count) != 1 || count <= 0 ||
        text[count]) {
        _exit(213);
    }
    if constexpr (__LDBL_MANT_DIG__ == 53) {
        if (memcmp(bytes, &low, sizeof(low))) {
            _exit(214);
        }
    } else if constexpr (__LDBL_MANT_DIG__ == 64) {
        const auto exponent = static_cast<uint16_t>(high);
        if (memcmp(bytes, &low, sizeof(low)) || memcmp(bytes + 8, &exponent, sizeof(exponent))) {
            _exit(215);
        }
    } else {
        constexpr bool kBig = __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__;
        if (memcmp(bytes + (kBig ? 0 : 8), &high, sizeof(high)) ||
            memcmp(bytes + (kBig ? 8 : 0), &low, sizeof(low))) {
            _exit(216);
        }
    }
}

/**
 * @brief Checks two radix conversions, nearest-even rounding and native extended precision.
 */
void Cycle() noexcept {
    Check(" -12.5e-1!", 0xbfa00000U, 0xbff4000000000000ULL);
    Check("+0X.8p+4", 0x41000000U, 0x4020000000000000ULL);
    Check("1.000000059604644775390625", 0x3f800000U, 0x3ff0000010000000ULL);
    Check("0x1.000003p0", 0x3f800002U, 0x3ff0000030000000ULL);

    /*
     * One plus 2^-63 rounds down on binary64, but the additional bit is
     * retained in both the explicit and implicit extended representations.
     */
    if constexpr (__LDBL_MANT_DIG__ == 53) {
        Extended("0x1.0000000000000002p0", 0, 0x3ff0000000000000ULL);
    } else if constexpr (__LDBL_MANT_DIG__ == 64) {
        Extended("0x1.0000000000000002p0", 0x3fff, 0x8000000000000001ULL);
    } else {
        Extended("0x1.0000000000000002p0", 0x3fff000000000000ULL, 0x0002000000000000ULL);
    }
}

/**
 * @brief Exercises the smallest values, sign propagation and rounding across word boundaries.
 */
void Rounding() noexcept {
    Check("-0.000e99999999", 0x80000000U, 0x8000000000000000ULL);
    Check("0x1.fffffffffffff8p0", 0x40000000U, 0x4000000000000000ULL);
    Check("0x1p-149", 1, 0x36a0000000000000ULL);
    Check("-0x1p-1074", 0x80000000U, 0x8000000000000001ULL);
    Check("0x1p-1075", 0, 0);
    Check("2.2250738585072014e-308", 0, 0x0010000000000000ULL);
    Check("0x1.fffffffffffffp1023", 0x7f800000U, 0x7fefffffffffffffULL);
    Check("1E+9999999999999999999999", 0x7f800000U, 0x7ff0000000000000ULL);
    Check("-inf!", 0xff800000U, 0xfff0000000000000ULL);
    Check("INFINITY", 0x7f800000U, 0x7ff0000000000000ULL);
    Check("NaN(token_9)", 0x7fc00000U, 0x7ff8000000000000ULL);

    /*
     * A distant positive digit must round up a decimal exactly halfway
     * between one and its next representable value in the target format.
     */
#if __LDBL_MANT_DIG__ == 113
    constexpr char kHalf[] =
        "1."
        "000000000000000000000000000000000096296497219361792652798897129246365926905082410769409761"
        "99693977832794189453125";
    constexpr uint64_t kHigh = 0x3fff000000000000ULL;
    constexpr uint64_t kLow  = 0;
    Extended("0x1p-16494", 0, 1);
#elif __LDBL_MANT_DIG__ == 64
    constexpr char kHalf[]   = "1.0000000000000000000542101086242752217003726400434970855712890625";
    constexpr uint64_t kHigh = 0x3fff;
    constexpr uint64_t kLow  = 0x8000000000000000ULL;
    Extended("0x1p-16445", 0, 1);
#else
    constexpr char     kHalf[] = "1.00000000000000011102230246251565404236316680908203125";
    constexpr uint64_t kHigh   = 0;
    constexpr uint64_t kLow    = 0x3ff0000000000000ULL;
    Extended("0x1p-1074", 0, 1);
#endif
    Extended(kHalf, kHigh, kLow);
    static char tail[960];
    memcpy(tail, kHalf, sizeof(kHalf) - 1);
    memset(tail + sizeof(kHalf) - 1, '0', sizeof(tail) - sizeof(kHalf));
    tail[sizeof(tail) - 2] = '1';
    Extended(tail, kHigh, kLow + 1);
}

/**
 * @brief Requires incomplete fields to fail without publishing a partial result.
 */
void Grammar() noexcept {
    float value;
    memset(&value, 0x55, sizeof(value));
    const uint32_t guard = 0x55555555;
    if (sscanf("1e+!", "%f", &value) || sscanf("0x.p2", "%A", &value) ||
        sscanf("Nan(x", "%G", &value) || sscanf("Infi", "%g", &value) ||
        sscanf("    ", "%e", &value) != EOF || memcmp(&value, &guard, sizeof(guard))) {
        _exit(217);
    }
    char           tail     = 0;
    const uint32_t expected = 0x3fc00000;
    if (sscanf("1.5e+6", "%3E%c", &value, &tail) != 2 || tail != 'e' ||
        memcmp(&value, &expected, sizeof(value)) || sscanf("-0x1.2p+3!", "%*a%c", &tail) != 1 ||
        tail != '!') {
        _exit(218);
    }
}

}  // namespace

/**
 * @brief Runs architecture-specific encodings and a common timed translation cycle.
 */
extern "C" [[noreturn]] void _start() noexcept {
    Grammar();
    Rounding();
    MeasureCycles("floating", Cycle);
    _exit(75);
}
