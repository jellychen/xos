/**
 * @file integer-oracle.cc
 * @brief Generates mixed-case integers from known magnitudes in all supported bases.
 */

#include "user/include/errno.h"
#include "user/include/stdlib.h"

/**
 * @brief Supplies native error storage isolated from the host runtime.
 * @return Address of the single test thread's error indicator.
 */
extern "C" int* MiniOSErrno() noexcept {
    static int error;
    return &error;
}

namespace {

/**
 * @brief Formats a known magnitude backwards and checks signed and unsigned parsing.
 * @param value Nonnegative value before applying the input sign.
 * @param base Radix from 2 to 36.
 * @param negative Whether to prepend a minus sign.
 * @return True when the magnitude, end pointer and error indicator all agree.
 */
bool Check(unsigned long long value, unsigned base, bool negative) noexcept {
    char        buffer[70]{};
    char* const suffix = buffer + sizeof(buffer) - 2;
    *suffix            = '!';
    char* start        = suffix;
    auto  remaining    = value;
    do {
        const unsigned digit = remaining % base;
        remaining /= base;
        const char letter = remaining & 1 ? 'a' : 'A';
        *--start          = static_cast<char>(digit < 10 ? '0' + digit : letter + digit - 10);
    } while (remaining);
    *--start = negative ? '-' : '+';
    *--start = ' ';

    char* end           = nullptr;
    errno               = EBUSY;
    const auto expected = negative ? 0ULL - value : value;
    if (strtoull(start, &end, base) != expected || end != suffix || errno != EBUSY) {
        return false;
    }

    const bool overflow = value > static_cast<unsigned long long>(__LONG_LONG_MAX__) + negative;
    const auto limit    = negative ? -__LONG_LONG_MAX__ - 1 : __LONG_LONG_MAX__;
    const auto result   = overflow ? limit : static_cast<long long>(expected);
    end                 = nullptr;
    return strtoll(start, &end, base) == result && end == suffix &&
           errno == (overflow ? ERANGE : EBUSY);
}

}  // namespace

/**
 * @brief Checks both signs at every binary transition and on pseudorandom inputs.
 * @return Zero on agreement or the failing radix.
 */
extern "C" int main() {
    unsigned long long state = 1;
    for (unsigned base = 2; base <= 36; ++base) {
        for (unsigned i = 0; i < 2048; ++i) {
            state            = state * 6364136223846793005ULL + 1;
            const auto value = i < 192 ? (1ULL << (i / 3)) + (i % 3) - 1 : i == 192 ? ~0ULL : state;
            if (!Check(value, base, false) || !Check(value, base, true)) {
                return static_cast<int>(base);
            }
        }
    }
    return 0;
}
