/**
 * @file scan-model.cc
 * @brief Checks input rounding against independent host decimal and hexadecimal conversion.
 */

#include "user/include/errno.h"
#include "user/include/pthread.h"
#include "user/include/stdio.h"
#include "user/include/string.h"

#include <stdint.h>

extern "C" double strtod(const char* text, char** end) noexcept;
extern "C" float  strtof(const char* text, char** end) noexcept;

/**
 * @brief The model uses only string input, leaving stream ownership to the target tests.
 */
extern "C" FILE* const MiniOSInput = nullptr;

/**
 * @brief Keeps conversion errors separate from the host reference library.
 * @return Writable host test error indicator.
 */
extern "C" int* MiniOSErrno() noexcept {
    static int error;
    return &error;
}

/**
 * @brief Detects any unexpected registration of stream cleanup for a string.
 * @param handler Unexpected cancellation handler.
 */
extern "C" void MiniOSPushCleanup(MiniOSCleanup* handler) noexcept {
    static_cast<void>(handler);
    __builtin_trap();
}

/**
 * @brief Rejects attempts to pop a non-existent stream cleanup handler.
 * @param execute Unexpected cleanup mode.
 */
extern "C" void MiniOSPopCleanup(int execute) noexcept {
    static_cast<void>(execute);
    __builtin_trap();
}

namespace {

/**
 * @brief Checks the consumed length and each destination bit, including the sign of zero.
 * @param text Complete decimal or hexadecimal input followed by an optional delimiter.
 * @return True when both precisions agree with the host.
 */
[[nodiscard]] bool Compare(const char* text) noexcept {
    char*      end    = nullptr;
    const auto wide   = strtod(text, &end);
    const auto narrow = strtof(text, nullptr);
    double     actual = 0;
    float      single = 0;
    int        first  = -1;
    int        second = -1;
    if (sscanf(text, "%lf%n", &actual, &first) != 1 ||
        sscanf(text, "%f%n", &single, &second) != 1 || first != end - text || second != first ||
        memcmp(&wide, &actual, sizeof(wide)) || memcmp(&narrow, &single, sizeof(narrow))) {
        printf(
            "Input %.128s double %a / %a float %a / %a consumed %d %d\n",
            text,
            wide,
            actual,
            static_cast<double>(narrow),
            static_cast<double>(single),
            first,
            second);
        return false;
    }
    return true;
}

}  // namespace

/**
 * @brief Covers finite binary64 exponent bins, extreme scales and tails beyond the digit cap.
 * @return Zero only after both formats agree on all generated inputs.
 */
int main() {
    uint64_t state = 89;
    char     text[1800];
    unsigned cases = 0;
    for (unsigned power = 0; power < 2047; ++power) {
        state = state * 6364136223846793005ULL + 1;
        const uint64_t bits =
            (static_cast<uint64_t>(power) << 52) | (state & 0x800fffffffffffffULL);
        const auto            value      = __builtin_bit_cast(double, bits);
        constexpr const char* kFormats[] = {"%a!", "%.17g;", "%.40e_", "%.320f/"};
        for (const char* format : kFormats) {
            const auto size = snprintf(text, sizeof(text), format, value);
            if (size <= 0 || size >= static_cast<int>(sizeof(text)) || !Compare(text)) {
                return 1;
            }
            cases += 2;
        }
    }

    /*
     * Halfway at one in both precisions, exactly zero and half the smallest
     * subnormal, followed by a tail too distant to retain in the accumulator.
     */
    constexpr const char* kInputs[] = {
        "1.00000000000000011102230246251565404236316680908203125",
        "1.000000059604644775390625",
        "0x1.000001p0",
        "0x1.000003p0",
        "0x1p-1075",
        "-0e9999999999999999999999",
        "1e-999999999999999999999",
        "2.2250738585072011e-308",
        "0x1.fffffffffffffp+1023",
        "0x.8p+4",
        "1.7976931348623157e308",
        ".5e-3"};
    for (const auto* input : kInputs) {
        if (!Compare(input)) {
            return 2;
        }
        cases += 2;
    }
    for (unsigned index = 0; index < 2; ++index) {
        const size_t count = strlen(kInputs[index]);
        memcpy(text, kInputs[index], count);
        memset(text + count, '0', 1400);
        text[count + 1400] = '1';
        text[count + 1401] = 0;
        if (!Compare(text)) {
            return 3;
        }
        cases += 2;
    }
    printf("Formatted input host comparisons %u PASS\n", cases);
    return 0;
}
