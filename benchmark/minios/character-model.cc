/**
 * @file character-model.cc
 * @brief Checks native conversions by enumerating UTF-8 byte strings in scalar order.
 */

#include "user/include/errno.h"
#include "user/include/locale.h"
#include "user/include/stdio.h"
#include "user/include/string.h"
#include "user/include/uchar.h"
#include "user/include/wchar.h"

/**
 * @brief Provides the reserved thread prefix for this single-threaded host test.
 * @return Aligned backing storage for errno and per-function conversion state.
 */
extern "C" int* MiniOSErrno() noexcept {
    alignas(16) static unsigned char storage[320]{};
    return reinterpret_cast<int*>(storage);
}

namespace {

/**
 * @brief Compares one byte sequence with an independently counted scalar value.
 * @param scalar Ordinal in the Unicode codespace, skipping the surrogate interval.
 * @param input A complete, shortest-form byte sequence.
 * @param size Length including the byte for the U+0000 case.
 * @return True when all input splits and both UTF encoders agree.
 */
bool Sequence(char32_t scalar, const char* input, size_t size) noexcept {
    mbstate_t state{};
    char      bytes[5]{};
    bytes[size] = '?';
    if (c32rtomb(bytes, scalar, &state) != size || bytes[size] != '?' ||
        memcmp(bytes, input, size) || !mbsinit(&state)) {
        return false;
    }

    for (size_t split = 0; split < size; ++split) {
        char32_t decoded = 0x110000;
        if (mbrtoc32(&decoded, input, split, &state) != static_cast<size_t>(-2) ||
            decoded != 0x110000 || (mbsinit(&state) != 0) != (split == 0) ||
            mbrtoc32(&decoded, input + split, size - split, &state) !=
                (scalar ? size - split : 0) ||
            decoded != scalar || !mbsinit(&state)) {
            return false;
        }
    }

    char16_t unit = 0;
    if (mbrtoc16(&unit, input, size, &state) != (scalar ? size : 0)) {
        return false;
    }
    mbstate_t encoder{};
    memset(bytes, '?', sizeof(bytes));
    if (scalar >= 0x10000) {
        if (unit != 0xd800 + (scalar - 0x10000) / 1024 || mbsinit(&state) ||
            c16rtomb(bytes, unit, &encoder) || mbsinit(&encoder) || bytes[0] != '?' ||
            mbrtoc16(&unit, "!", 1, &state) != static_cast<size_t>(-3) ||
            unit != 0xdc00 + scalar % 1024) {
            return false;
        }
    } else if (unit != scalar) {
        return false;
    }
    return mbsinit(&state) && c16rtomb(bytes, unit, &encoder) == size &&
           !memcmp(bytes, input, size) && bytes[size] == '?' && mbsinit(&encoder);
}

/**
 * @brief Classifies every two-byte prefix, including early impossible continuations.
 * @return True when errors, incomplete sequences and consumed lengths all match.
 */
bool Prefixes() noexcept {
    for (unsigned prefix = 0; prefix < 65536; ++prefix) {
        const unsigned lead     = prefix / 256;
        const unsigned second   = prefix % 256;
        const char     input[]  = {static_cast<char>(lead), static_cast<char>(second)};
        const unsigned lower    = lead == 0xe0 ? 0xa0 : lead == 0xf0 ? 0x90 : 0x80;
        const unsigned upper    = lead == 0xed ? 0x9f : lead == 0xf4 ? 0x8f : 0xbf;
        const bool     invalid  = lead < 0xc2 || lead > 0xf4 || second < lower || second > upper;
        const size_t   expected = lead < 128    ? static_cast<size_t>(lead != 0)
                                  : invalid     ? SIZE_MAX
                                  : lead < 0xe0 ? 2
                                                : static_cast<size_t>(-2);
        mbstate_t      state{};
        errno = 0;
        if (mbrlen(input, sizeof(input), &state) != expected ||
            (expected == SIZE_MAX && errno != EILSEQ)) {
            return false;
        }
    }
    return true;
}

}  // namespace

/**
 * @brief Enumerates bytes using the UTF-8 production ranges instead of the native encoder.
 * @return Zero after checking every scalar and two-byte prefix.
 */
int main() {
    if (!setlocale(LC_ALL, "C.UTF-8") || !Prefixes()) {
        return 1;
    }
    char32_t ordinal = 0;
    for (unsigned lead = 0; lead <= 0xf4; ++lead) {
        if (lead >= 0x80 && lead < 0xc2) {
            continue;
        }
        const size_t   size = lead < 0x80 ? 1 : lead < 0xe0 ? 2 : lead < 0xf0 ? 3 : 4;
        const unsigned low  = lead == 0xe0 ? 0xa0 : lead == 0xf0 ? 0x90 : 0x80;
        const unsigned high = lead == 0xed ? 0x9f : lead == 0xf4 ? 0x8f : 0xbf;
        for (unsigned b = low; b <= (size < 2 ? low : high); ++b) {
            for (unsigned c = 0x80; c <= (size < 3 ? 0x80 : 0xbf); ++c) {
                for (unsigned e = 0x80; e <= (size < 4 ? 0x80 : 0xbf); ++e) {
                    const char text[] = {
                        static_cast<char>(lead),
                        static_cast<char>(b),
                        static_cast<char>(c),
                        static_cast<char>(e)};
                    if (ordinal == 0xd800) {
                        ordinal = 0xe000;
                    }
                    if (!Sequence(ordinal, text, size)) {
                        printf("Conversion mismatch U+%06x\n", static_cast<unsigned>(ordinal));
                        return 2;
                    }
                    ++ordinal;
                }
            }
        }
    }
    if (ordinal != 0x110000) {
        return 3;
    }
    printf("UTF-8 scalars 1112064, all split points, UTF-16 pairs and 65536 prefixes PASS\n");
    return 0;
}
