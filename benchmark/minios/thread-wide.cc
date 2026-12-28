/**
 * @file thread-wide.cc
 * @brief Bounded wide strings, portable character classes and explicit locales.
 */

#include "thread-timing.h"

#include "user/include/ctype.h"
#include "user/include/errno.h"
#include "user/include/limits.h"
#include "user/include/locale.h"
#include "user/include/stdlib.h"
#include "user/include/wchar.h"
#include "user/include/wctype.h"

namespace {

/**
 * @brief Compares all portable byte classes to their promoted wide counterparts.
 */
void Classes() noexcept {
#if MINIOS_MODULE_locale
    auto handle = newlocale(LC_ALL_MASK, "C", nullptr);
    if (!handle) {
        _exit(166);
    }
#endif
    for (int byte = 0; byte <= 255; ++byte) {
        const auto code = static_cast<wint_t>(byte);
        if (!!iswalnum(code) != !!isalnum(byte) || !!iswalpha(code) != !!isalpha(byte) ||
            !!iswblank(code) != !!isblank(byte) || !!iswcntrl(code) != !!iscntrl(byte) ||
            !!iswdigit(code) != !!isdigit(byte) || !!iswgraph(code) != !!isgraph(byte) ||
            !!iswlower(code) != !!islower(byte) || !!iswprint(code) != !!isprint(byte) ||
            !!iswpunct(code) != !!ispunct(byte) || !!iswspace(code) != !!isspace(byte) ||
            !!iswupper(code) != !!isupper(byte) || !!iswxdigit(code) != !!isxdigit(byte) ||
            towupper(code) != static_cast<wint_t>(toupper(byte)) ||
            towlower(code) != static_cast<wint_t>(tolower(byte))) {
            _exit(167);
        }
#if MINIOS_MODULE_locale
        if (!!iswalnum_l(code, handle) != !!isalnum(byte) ||
            !!iswalpha_l(code, handle) != !!isalpha(byte) ||
            !!iswblank_l(code, handle) != !!isblank(byte) ||
            !!iswcntrl_l(code, handle) != !!iscntrl(byte) ||
            !!iswdigit_l(code, handle) != !!isdigit(byte) ||
            !!iswgraph_l(code, handle) != !!isgraph(byte) ||
            !!iswlower_l(code, handle) != !!islower(byte) ||
            !!iswprint_l(code, handle) != !!isprint(byte) ||
            !!iswpunct_l(code, handle) != !!ispunct(byte) ||
            !!iswspace_l(code, handle) != !!isspace(byte) ||
            !!iswupper_l(code, handle) != !!isupper(byte) ||
            !!iswxdigit_l(code, handle) != !!isxdigit(byte) ||
            towupper_l(code, handle) != static_cast<wint_t>(toupper(byte)) ||
            towlower_l(code, handle) != static_cast<wint_t>(tolower(byte))) {
            _exit(168);
        }
#endif
    }
    if (wctype("missing") || wctrans("missing") || iswalpha(WEOF) || towupper(WEOF) != WEOF ||
        !iswctype('0', wctype("xdigit")) || towctrans('q', wctrans("toupper")) != 'Q' ||
        wcwidth(0) || wcwidth('\t') != -1 || wcswidth(L"ab\n", 3) != -1 ||
        wcswidth(L"ab\n", 2) != 2) {
        _exit(169);
    }
#if MINIOS_MODULE_locale
    wchar_t key[5]{};
    if (!iswctype_l('Z', wctype_l("upper", handle), handle) ||
        towctrans_l('Z', wctrans_l("tolower", handle), handle) != 'z' ||
        wcscoll_l(L"ab", L"ac", handle) >= 0 || wcscasecmp_l(L"ab", L"AB", handle) ||
        wcsncasecmp_l(L"ab", L"AD", 1, handle) || wcsxfrm_l(key, L"key", 5, handle) != 3 ||
        wcscmp(key, L"key")) {
        _exit(170);
    }
#if MINIOS_MODULE_utf8
    if (!setlocale(LC_CTYPE, "C.UTF-8") || !iswalpha(0x4e2d) || iswalpha_l(0x4e2d, handle) ||
        towupper(0xe9) != 0xc9 || towupper_l(0xe9, handle) != 0xe9 || towlower(0x3a3) != 0x3c3 ||
        wcswidth(L"A\u4e2d\u0301", 3) != 3 || !setlocale(LC_CTYPE, "C")) {
        _exit(171);
    }
#endif
    freelocale(handle);
#endif
}

/**
 * @brief Exercises overlapping movement, truncation, zero padding and exact capacity.
 */
void Bounded() noexcept {
    wchar_t buffer[9] = L"abcde";
    if (wmemmove(buffer + 1, buffer, 5) != buffer + 1 || wmemcmp(buffer, L"aabcde", 6) ||
        wmemmove(buffer, buffer + 1, 5) != buffer || wmemcmp(buffer, L"abcde", 5) ||
        wmemset(buffer + 1, 0, 2) != buffer + 1 || wmemchr(buffer, 'd', 5) != buffer + 3 ||
        wmemchr(buffer, 'd', 3) || wcsnlen(buffer, 4) != 1 || wcslcpy(buffer, L"abcd", 3) != 4 ||
        wcscmp(buffer, L"ab") || buffer[3] != 'd' || wcslcat(buffer, L"xyz", 4) != 5 ||
        wcscmp(buffer, L"abx") || wcslcat(buffer, L"T", 2) != 3 || buffer[2] != 'x' ||
        wcslcpy(nullptr, L"abc", 0) != 3 || wcsxfrm(nullptr, L"ab", 0) != 2) {
        _exit(172);
    }
    if (wcpncpy(buffer, L"z", 4) != buffer + 1 || buffer[2] || buffer[3] ||
        wcpncpy(buffer, L"ABCDE", 3) != buffer + 3 || wmemcmp(buffer, L"ABC", 3) ||
        wcsncpy(buffer, L"p", 3) != buffer || buffer[1] || buffer[2] ||
        wcpcpy(buffer, L"ab") != buffer + 2 || wcscat(buffer, L"cd") != buffer ||
        wcsncat(buffer, L"EFG", 2) != buffer || wcscmp(buffer, L"abcdEF") ||
        wcscpy(buffer, L"abc") != buffer || wcscoll(buffer, L"abd") >= 0 ||
        wmemcpy(buffer, L"xy", 3) != buffer || wcscasecmp(buffer, L"XY")) {
        _exit(173);
    }
}

/**
 * @brief Checks signed endpoints and that wide characters cannot alias ASCII through narrowing.
 */
void Numbers() noexcept {
    wchar_t* end = nullptr;
    if (wcstol(L" -0x2a!", &end, 0) != -42 || *end != '!' ||
        wcstoul(L"-1", nullptr, 10) != ULONG_MAX ||
        wcstoll(L"-9223372036854775808", nullptr, 10) != LLONG_MIN ||
        wcstoull(L"18446744073709551616Z", &end, 10) != ULLONG_MAX || *end != 'Z' ||
        errno != ERANGE || wcstol(L"\u0131", &end, 10) || *end != 0x131 ||
        wcstol(L"1", nullptr, 37) || errno != EINVAL) {
        _exit(174);
    }
}

/**
 * @brief Allocates a string, searches it and interleaves two token cursors before release.
 */
void Cycle() noexcept {
    auto*    first    = wcsdup(L"one,two,,");
    wchar_t  second[] = L"a:b";
    wchar_t* a        = nullptr;
    wchar_t* b        = nullptr;
    if (!first || wcslen(first) != 9 || wcschr(first, 0) != first + 9 ||
        wcsrchr(first, 'o') != first + 6 || wcsstr(first, L"two") != first + 4 ||
        wcsstr(first, L"") != first || wcsstr(first, L"missing") ||
        wcspbrk(first, L",:") != first + 3 || wcscspn(first, L"o") || wcsspn(first, L"eno") != 3 ||
        wcsncmp(first, L"oneX", 3) || wcsncasecmp(first, L"ONE", 3) ||
        wcscmp(wcstok(first, L",", &a), L"one") || wcscmp(wcstok(second, L":", &b), L"a") ||
        wcscmp(wcstok(nullptr, L",", &a), L"two") || wcscmp(wcstok(nullptr, L":", &b), L"b") ||
        wcstok(nullptr, L",", &a) || wcstok(nullptr, L":", &b)) {
        _exit(175);
    }
    free(first);
}

}  // namespace

/**
 * @brief Runs the same wide string program with or without the locale module.
 */
extern "C" [[noreturn]] void _start() noexcept {
    Classes();
    Bounded();
    Numbers();
    MeasureCycles("wide", Cycle);
    _exit(78);
}
