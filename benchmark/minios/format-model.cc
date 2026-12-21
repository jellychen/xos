/**
 * @file format-model.cc
 * @brief Compares the bounded formatter with the independent host runtime in the C locale.
 */

#include "user/format-output.h"

#include "user/include/errno.h"
#include "user/include/string.h"

#include <stdint.h>

extern "C" int MiniOSBounded(char* data, size_t capacity, const char* format, ...) noexcept;

/*
 * Only bounded memory output is under test here. Stream behavior runs in the target images.
 */
extern "C" FILE* const MiniOSOutput = nullptr;

extern "C" int* MiniOSErrno() noexcept {
    static int error;
    return &error;
}

namespace XOS::MiniOS::Detail {

size_t WriteFormatted(FILE&, const char*, size_t) noexcept {
    __builtin_trap();
}

}  // namespace XOS::MiniOS::Detail

namespace {

unsigned g_cases{};

/**
 * @brief Compares the full buffer including guard bytes outside the requested range.
 */
template <typename Value>
bool Compare(const char* format, Value value, int width, int precision, size_t capacity) noexcept {
    char expected[1200], actual[1200];
    memset(expected, 0x55, sizeof(expected));
    memset(actual, 0x55, sizeof(actual));
    const int reference = snprintf(expected, capacity, format, width, precision, value);
    const int result    = MiniOSBounded(actual, capacity, format, width, precision, value);
    ++g_cases;
    if (reference < 0 || result != reference || memcmp(expected, actual, sizeof(expected))) {
        printf(
            "case %u %s width %d precision %d capacity %zu lengths %d and %d\n",
            g_cases,
            format,
            width,
            precision,
            capacity,
            reference,
            result);
        if (capacity) {
            printf("expected %.100s, got %.100s\n", expected, actual);
        }
        return false;
    }
    return true;
}

/**
 * @brief Derives a normalized hexadecimal reference from host floating operations.
 * @details Some host libraries truncate a partially retained hexadecimal nibble.
 * Scaling and rounding the significand separately also handles subnormals uniformly.
 */
bool CheckHex(double value, int width, int precision, size_t capacity) noexcept {
    int          power    = 0;
    const double fraction = __builtin_frexp(__builtin_fabs(value), &power) * 2;
    power -= value != 0;
    const int  digits = precision < 0 || precision > 13 ? 13 : precision;
    const auto units =
        static_cast<unsigned long long>(__builtin_nearbyint(__builtin_ldexp(fraction, 4 * digits)));
    char scaled[20];
    snprintf(scaled, sizeof(scaled), "%0*llx", digits + 1, units);
    int places = precision < 0 ? 13 : precision;
    while (precision < 0 && places && scaled[places] == '0') {
        --places;
    }
    char body[90];
    int  length    = 0;
    body[length++] = scaled[0];
    if (places) {
        body[length++] = '.';
    }
    for (int i = 1; i <= places; ++i) {
        body[length++] = i <= digits ? scaled[i] : '0';
    }
    length += snprintf(body + length, sizeof(body) - length, "p%+d", power);
    const char sign = __builtin_signbit(value) ? '-' : '+';
    char       expected[1200];
    char       actual[1200];
    memset(expected, 0x55, sizeof(expected));
    memset(actual, 0x55, sizeof(actual));
    const int pad       = (width < 0 ? -width : width) - length - 3;
    const int count     = pad > 0 ? pad : 0;
    const int reference = snprintf(
        expected,
        capacity,
        "%c0x%.*s%s%*s",
        sign,
        width > 0 ? count : 0,
        "000000000000000000000000000000000000",
        body,
        width < 0 ? count : 0,
        "");
    const int result = MiniOSBounded(actual, capacity, "%+0*.*a", width, precision, value);
    ++g_cases;
    if (reference != result || memcmp(expected, actual, sizeof(expected))) {
        printf(
            "hex case %u width %d precision %d capacity %zu\n",
            g_cases,
            width,
            precision,
            capacity);
        return false;
    }
    return true;
}

/**
 * @brief Covers cancellation near powers of two, carry across decimal decades and truncation.
 */
bool Sample(uint64_t bits, unsigned index) noexcept {
    const double     value        = __builtin_bit_cast(double, bits);
    constexpr int    kPrecision[] = {-1, 0, 1, 2, 5, 6, 8, 13, 15, 16, 17, 24, 50};
    constexpr size_t kCapacity[]  = {0, 1, 4, 13, 47, 1199, 1199};
    const int        width        = static_cast<int>(index % 71) - 35;
    const int        precision    = kPrecision[index % 13];
    const size_t     size         = kCapacity[index % 7];
    return Compare("%+0*.*f", value, width, precision, size) &&
           Compare("% #*.*E", value, width, precision, size) &&
           Compare("%*.*g", value, width, precision, size) &&
           Compare("%-#*.*G", value, width, precision, size) &&
           CheckHex(value, width, precision, size) &&
           Compare("%#0*.*llx", static_cast<unsigned long long>(bits), width, precision, size) &&
           Compare("%#*.*llo", static_cast<unsigned long long>(bits), width, precision, size) &&
           Compare("%+0*.*lld", static_cast<long long>(bits), width, precision, size);
}

}  // namespace

int main() {
    uint64_t state = 41;
    for (unsigned i = 0; i < 2047; ++i) {
        const uint64_t power    = static_cast<uint64_t>(i) << 52;
        state                   = state * 6364136223846793005ULL + 1;
        const uint64_t fraction = state & ((uint64_t{1} << 52) - 1);
        if (!Sample(power, i) || !Sample(power | fraction | (state & (uint64_t{1} << 63)), i + 3) ||
            !Sample(power + ((uint64_t{1} << 52) - 1), i + 5)) {
            return 1;
        }
    }
    if (!Compare("%#*.*f", __builtin_bit_cast(double, uint64_t{1}), 0, 1074, 1199) ||
        !Compare("%+*.*g", __DBL_MAX__, 0, 309, 1199)) {
        return 1;
    }
    printf("Formatted output host comparisons %u PASS\n", g_cases);
    return 0;
}
