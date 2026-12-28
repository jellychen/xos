/**
 * @file thread-codec.cc
 * @brief Restartable byte, wide, UTF-16 and UTF-32 conversions on native user ABIs.
 */

#include "thread-timing.h"

#include "user/include/errno.h"
#include "user/include/limits.h"
#include "user/include/locale.h"
#include "user/include/stdio.h"
#include "user/include/stdlib.h"
#include "user/include/string.h"
#include "user/include/uchar.h"
#include "user/include/wchar.h"

namespace {

constexpr size_t kIncomplete = static_cast<size_t>(-2);

/**
 * @brief Verifies every byte in the initial C locale, including NUL and high bytes.
 */
void Portable() noexcept {
    mbstate_t state{};
    wchar_t   value = 0;
    char      bytes[4]{};
    for (int i = 0; i <= UCHAR_MAX; ++i) {
        const char   byte   = static_cast<char>(i);
        const size_t length = i ? 1 : 0;
        if (btowc(i) != static_cast<wint_t>(i) || wctob(btowc(i)) != i ||
            mbrtowc(&value, &byte, 1, &state) != length || value != static_cast<wchar_t>(i) ||
            wcrtomb(bytes, value, &state) != 1 || bytes[0] != byte ||
            mbrlen(&byte, 1, &state) != length || !mbsinit(&state)) {
            _exit(156);
        }
    }
    if (btowc(EOF) != WEOF || wctob(WEOF) != EOF || !mbsinit(nullptr) ||
        mbrtowc(&value, "", 0, &state) != kIncomplete || wcrtomb(bytes, 256, &state) != SIZE_MAX ||
        errno != EILSEQ || mbrlen(nullptr, 0, nullptr) || wcrtomb(nullptr, 256, nullptr) != 1 ||
        mblen(nullptr, 0) || wctomb(nullptr, 0) || mbtowc(nullptr, nullptr, 0)) {
        _exit(157);
    }
}

#if MINIOS_MODULE_utf8
constexpr char    kText[] = "A\xe4\xb8\xad\xf0\x9f\x98\x80";
constexpr wchar_t kWide[] = {L'A', 0x4e2d, 0x1f600, 0};

/**
 * @brief Checks split input, a non-consuming second UTF-16 unit and independent null states.
 */
void Split() noexcept {
    mbstate_t state{};
    char16_t  unit = 0;
    char32_t  code = 0;
    char      bytes[4]{};
    if (mbrtoc16(&unit, kText + 4, 2, &state) != kIncomplete || mbsinit(&state) ||
        mbrtoc16(&unit, kText + 6, 2, &state) != 2 || unit != 0xd83d || mbsinit(&state) ||
        mbrtoc16(&unit, kText, 0, &state) != static_cast<size_t>(-3) || unit != 0xde00 ||
        !mbsinit(&state) || c16rtomb(bytes, 0xd83d, &state) || mbsinit(&state) ||
        c16rtomb(bytes, 0xde00, &state) != 4 || memcmp(bytes, kText + 4, 4) || !mbsinit(&state)) {
        _exit(158);
    }
    if (mbrlen(kText + 4, 1, nullptr) != kIncomplete ||
        mbrtoc32(&code, kText + 1, 2, nullptr) != kIncomplete ||
        mbrtowc(nullptr, kText, 1, nullptr) != 1 || mbrlen(kText + 5, 3, nullptr) != 3 ||
        mbrtoc32(&code, kText + 3, 1, nullptr) != 1 || code != 0x4e2d ||
        c32rtomb(bytes, code, nullptr) != 3 || memcmp(bytes, kText + 1, 3) || btowc(0xc2) != WEOF ||
        wctob(0x4e2d) != EOF || mblen(kText + 1, 3) != 3) {
        _exit(159);
    }
}

/**
 * @brief Rejects malformed prefixes, invalid scalar values and isolated surrogates.
 */
void Errors() noexcept {
    constexpr const char* kInvalid[] = {
        "\x80",
        "\xc0\x80",
        "\xe0\x80",
        "\xed\xa0",
        "\xf4\x90",
        "\xf5",
        "\xf0\x80",
        "\xc3x",
        "\xe4\xb8"};
    for (auto* sequence : kInvalid) {
        mbstate_t state{};
        errno = 0;
        if (mbrlen(sequence, strlen(sequence) + 1, &state) != SIZE_MAX || errno != EILSEQ) {
            _exit(160);
        }
    }
    mbstate_t   state{};
    char        bytes[4]{};
    const char* invalid = "ok\xff";
    const char* cursor  = invalid;
    wchar_t     buffer[4]{};
    if (c16rtomb(bytes, 0xdc00, nullptr) != SIZE_MAX || errno != EILSEQ ||
        c32rtomb(bytes, 0x110000, nullptr) != SIZE_MAX || errno != EILSEQ ||
        wcrtomb(bytes, 0xd800, nullptr) != SIZE_MAX || errno != EILSEQ ||
        mbsrtowcs(buffer, &cursor, 4, &state) != SIZE_MAX || errno != EILSEQ ||
        cursor != invalid + 2 || buffer[1] != 'k') {
        _exit(161);
    }
}

/**
 * @brief Checks source advancement for bounded conversions and side-effect-free sizing.
 */
void Ranges() noexcept {
    mbstate_t   state{};
    const char* input = kText;
    wchar_t     wide[4]{};
    if (mbsnrtowcs(wide, &input, 2, 4, &state) != 1 || input != kText + 2 || wide[0] != L'A' ||
        mbsinit(&state) || mbsrtowcs(nullptr, &input, 0, &state) != 2 || input != kText + 2 ||
        mbsinit(&state) || mbsrtowcs(wide + 1, &input, 3, &state) != 2 || input ||
        memcmp(kWide, wide, sizeof(kWide)) || !mbsinit(&state)) {
        _exit(162);
    }
    const wchar_t* source = kWide;
    char           bytes[10]{};
    bytes[1] = '?';
    if (wcsrtombs(nullptr, &source, 0, &state) != 8 || source != kWide ||
        wcsnrtombs(bytes, &source, 3, 3, &state) != 1 || source != kWide + 1 || bytes[1] != '?' ||
        wcsrtombs(bytes + 1, &source, 7, &state) != 7 || source != kWide + 3 ||
        wcsrtombs(bytes + 8, &source, 1, &state) || source || memcmp(kText, bytes, sizeof(kText))) {
        _exit(163);
    }
}
#else
constexpr char    kText[] = "A\x80\xff";
constexpr wchar_t kWide[] = {L'A', 0x80, 0xff, 0};
#endif

/**
 * @brief Checks an entire multibyte round trip and single-unit entry points.
 */
void Cycle() noexcept {
    wchar_t    wide[4]{};
    char       bytes[sizeof(kText)]{};
    wchar_t    last   = 0;
    const auto length = sizeof(kText) - 1;
    if (mbstowcs(wide, kText, 4) != 3 || memcmp(wide, kWide, sizeof(kWide)) ||
        wcstombs(bytes, wide, sizeof(bytes)) != length || memcmp(bytes, kText, sizeof(kText)) ||
        mbtowc(&last, kText + 1, length - 1) != static_cast<int>(MB_CUR_MAX == 4 ? 3 : 1) ||
        last != kWide[1] || wctomb(bytes, last) != static_cast<int>(MB_CUR_MAX == 4 ? 3 : 1)) {
        _exit(164);
    }
}

}  // namespace

/**
 * @brief Uses only the single-byte profile when UTF-8 is compiled out.
 */
extern "C" [[noreturn]] void _start() noexcept {
    Portable();
#if MINIOS_MODULE_utf8
    if (!setlocale(LC_CTYPE, "C.UTF-8") || MB_CUR_MAX != 4) {
        _exit(165);
    }
    Split();
    Errors();
    Ranges();
#endif
    MeasureCycles("codec", Cycle);
    _exit(77);
}
