/**
 * @file wctype.cc
 * @brief Wide character classes and simple case mappings.
 */

#include "user/include/wctype.h"

#include "user/include/string.h"
#include "user/locale-state.h"

namespace {

using XOS::MiniOS::Detail::UsesUtf8;
#if MINIOS_MODULE_locale
using XOS::MiniOS::Detail::IsUtf8Locale;
#endif

/*
 * One bit per portable class. The descriptor number is also the bit tested
 * by iswctype, so queries do not need a string lookup on the hot path.
 */
constexpr wctype_t  kAlnum   = 1u << 0;
constexpr wctype_t  kAlpha   = 1u << 1;
constexpr wctype_t  kBlank   = 1u << 2;
constexpr wctype_t  kCntrl   = 1u << 3;
constexpr wctype_t  kDigit   = 1u << 4;
constexpr wctype_t  kGraph   = 1u << 5;
constexpr wctype_t  kLower   = 1u << 6;
constexpr wctype_t  kPrint   = 1u << 7;
constexpr wctype_t  kPunct   = 1u << 8;
constexpr wctype_t  kSpace   = 1u << 9;
constexpr wctype_t  kUpper   = 1u << 10;
constexpr wctype_t  kXdigit  = 1u << 11;
constexpr wctrans_t kToLower = 1;
constexpr wctrans_t kToUpper = 2;

/**
 * @brief Maps one character using the one-to-one pairs supported by the codeset.
 * @param value Wide character or WEOF.
 * @param mapping Selected transformation.
 * @param utf8 Whether extended mappings are active.
 * @return Mapped character, or the original character for an unknown pair.
 */
[[nodiscard]] wint_t Map(wint_t value, wctrans_t mapping, bool utf8) noexcept {
    const auto code = static_cast<uint32_t>(value);
    if (mapping == kToLower) {
        if ((code >= 'A' && code <= 'Z') ||
            (utf8 && ((code >= 0xc0 && code <= 0xde && code != 0xd7) ||
                      (code >= 0x391 && code <= 0x3ab && code != 0x3a2) ||
                      (code >= 0x410 && code <= 0x42f)))) {
            return value + 32;
        }
        if (utf8 && code == 0x178) {
            return 0xff;
        }
        if (utf8 && code == 0x401) {
            return 0x451;
        }
    } else if (mapping == kToUpper) {
        if (utf8 && code == 0x3c2) {
            return 0x3a3;
        }
        if ((code >= 'a' && code <= 'z') ||
            (utf8 && ((code >= 0xe0 && code <= 0xfe && code != 0xf7) ||
                      (code >= 0x3b1 && code <= 0x3cb) || (code >= 0x430 && code <= 0x44f)))) {
            return value - 32;
        }
        if (utf8 && code == 0xff) {
            return 0x178;
        }
        if (utf8 && code == 0x451) {
            return 0x401;
        }
    }
    return value;
}

/**
 * @brief Computes the portable classes and the supported UTF-8 extensions.
 * @param value Wide character or WEOF.
 * @param utf8 Whether to recognize characters outside the portable set.
 * @return The union of matching class descriptors.
 */
[[nodiscard]] wctype_t Classes(wint_t value, bool utf8) noexcept {
    const auto code = static_cast<uint32_t>(value);
    if (code < 32 || code == 127) {
        return kCntrl | (code == '\t' ? kBlank : 0) | (code >= 9 && code <= 13 ? kSpace : 0);
    }
    if (code == ' ') {
        return kSpace | kBlank | kPrint;
    }
    if (code >= '0' && code <= '9') {
        return kPrint | kGraph | kAlnum | kDigit | kXdigit;
    }
    if (code >= 128) {
        if (!utf8 || code > 0x10ffff || (code >= 0xd800 && code <= 0xdfff)) {
            return 0;
        }
        if (code < 0xa0) {
            return kCntrl;
        }
        if (code == 0x2028 || code == 0x2029) {
            return kCntrl | kSpace;
        }
        if (code == 0x1680 || (code >= 0x2000 && code <= 0x200a && code != 0x2007) ||
            code == 0x205f || code == 0x3000) {
            return kPrint | kSpace | kBlank;
        }
        if ((code >= 0x3400 && code <= 0x4dbf) || (code >= 0x4e00 && code <= 0x9fff) ||
            (code >= 0x3041 && code <= 0x3096) || (code >= 0x30a1 && code <= 0x30fa) ||
            (code >= 0xac00 && code <= 0xd7a3)) {
            return kPrint | kGraph | kAlnum | kAlpha;
        }
    }
    constexpr auto kLetter = kPrint | kGraph | kAlnum | kAlpha;
    if (Map(value, kToLower, utf8) != value) {
        return kLetter | kUpper | (code <= 'F' ? kXdigit : 0);
    }
    if (Map(value, kToUpper, utf8) != value || (utf8 && code == 0xdf)) {
        return kLetter | kLower | (code <= 'f' ? kXdigit : 0);
    }
    return kPrint | kGraph | kPunct;
}

}  // namespace

/**
 * @brief Tests for letters or decimal digits.
 * @param value Input wide character or WEOF.
 * @return Nonzero for a match.
 */
extern "C" int iswalnum(wint_t value) noexcept {
    return Classes(value, UsesUtf8()) & kAlnum;
}

/**
 * @brief Tests for letters.
 * @param value Input wide character or WEOF.
 * @return Nonzero for a match.
 */
extern "C" int iswalpha(wint_t value) noexcept {
    return Classes(value, UsesUtf8()) & kAlpha;
}

/**
 * @brief Tests for horizontal spaces.
 * @param value Input wide character or WEOF.
 * @return Nonzero for a match.
 */
extern "C" int iswblank(wint_t value) noexcept {
    return Classes(value, UsesUtf8()) & kBlank;
}

/**
 * @brief Tests for control characters.
 * @param value Input wide character or WEOF.
 * @return Nonzero for a match.
 */
extern "C" int iswcntrl(wint_t value) noexcept {
    return Classes(value, UsesUtf8()) & kCntrl;
}

/**
 * @brief Tests for decimal digits.
 * @param value Input wide character or WEOF.
 * @return Nonzero for a match.
 */
extern "C" int iswdigit(wint_t value) noexcept {
    return Classes(value, UsesUtf8()) & kDigit;
}

/**
 * @brief Tests for printing characters other than spaces.
 * @param value Input wide character or WEOF.
 * @return Nonzero for a match.
 */
extern "C" int iswgraph(wint_t value) noexcept {
    return Classes(value, UsesUtf8()) & kGraph;
}

/**
 * @brief Tests for lowercase letters.
 * @param value Input wide character or WEOF.
 * @return Nonzero for a match.
 */
extern "C" int iswlower(wint_t value) noexcept {
    return Classes(value, UsesUtf8()) & kLower;
}

/**
 * @brief Tests for printing characters.
 * @param value Input wide character or WEOF.
 * @return Nonzero for a match.
 */
extern "C" int iswprint(wint_t value) noexcept {
    return Classes(value, UsesUtf8()) & kPrint;
}

/**
 * @brief Tests for punctuation.
 * @param value Input wide character or WEOF.
 * @return Nonzero for a match.
 */
extern "C" int iswpunct(wint_t value) noexcept {
    return Classes(value, UsesUtf8()) & kPunct;
}

/**
 * @brief Tests for white space.
 * @param value Input wide character or WEOF.
 * @return Nonzero for a match.
 */
extern "C" int iswspace(wint_t value) noexcept {
    return Classes(value, UsesUtf8()) & kSpace;
}

/**
 * @brief Tests for uppercase letters.
 * @param value Input wide character or WEOF.
 * @return Nonzero for a match.
 */
extern "C" int iswupper(wint_t value) noexcept {
    return Classes(value, UsesUtf8()) & kUpper;
}

/**
 * @brief Tests for hexadecimal digits.
 * @param value Input wide character or WEOF.
 * @return Nonzero for a match.
 */
extern "C" int iswxdigit(wint_t value) noexcept {
    return Classes(value, UsesUtf8()) & kXdigit;
}

/**
 * @brief Applies the lowercase mapping.
 * @param value Input wide character or WEOF.
 * @return Mapped character or the input if unchanged.
 */
extern "C" wint_t towlower(wint_t value) noexcept {
    return Map(value, kToLower, UsesUtf8());
}

/**
 * @brief Applies the uppercase mapping.
 * @param value Input wide character or WEOF.
 * @return Mapped character or the input if unchanged.
 */
extern "C" wint_t towupper(wint_t value) noexcept {
    return Map(value, kToUpper, UsesUtf8());
}

/**
 * @brief Looks up a named character class.
 * @param name Portable class name.
 * @return Class descriptor or zero if unknown.
 */
extern "C" wctype_t wctype(const char* name) noexcept {
    static constexpr const char* kNames[] = {
        "alnum",
        "alpha",
        "blank",
        "cntrl",
        "digit",
        "graph",
        "lower",
        "print",
        "punct",
        "space",
        "upper",
        "xdigit"};
    wctype_t bit = 1;
    for (const auto* candidate : kNames) {
        if (!strcmp(name, candidate)) {
            return bit;
        }
        bit <<= 1;
    }
    return 0;
}

/**
 * @brief Looks up a named case mapping.
 * @param name Mapping name.
 * @return Transformation descriptor or zero if unknown.
 */
extern "C" wctrans_t wctrans(const char* name) noexcept {
    if (!strcmp(name, "tolower")) {
        return kToLower;
    }
    return !strcmp(name, "toupper") ? kToUpper : 0;
}

/**
 * @brief Tests a character against a class descriptor.
 * @param value Input wide character or WEOF.
 * @param descriptor Class obtained from wctype.
 * @return Nonzero for a match.
 */
extern "C" int iswctype(wint_t value, wctype_t descriptor) noexcept {
    return Classes(value, UsesUtf8()) & descriptor;
}

/**
 * @brief Applies a transformation descriptor.
 * @param value Input wide character or WEOF.
 * @param mapping Mapping obtained from wctrans.
 * @return Mapped character or the original input.
 */
extern "C" wint_t towctrans(wint_t value, wctrans_t mapping) noexcept {
    return Map(value, mapping, UsesUtf8());
}

#if MINIOS_MODULE_locale
/**
 * @brief Tests for letters or decimal digits.
 * @param value Input wide character or WEOF.
 * @param locale Explicit locale borrowed for this operation.
 * @return Nonzero for a match.
 */
extern "C" int iswalnum_l(wint_t value, locale_t locale) noexcept {
    return Classes(value, IsUtf8Locale(locale)) & kAlnum;
}

/**
 * @brief Tests for letters.
 * @param value Input wide character or WEOF.
 * @param locale Explicit locale borrowed for this operation.
 * @return Nonzero for a match.
 */
extern "C" int iswalpha_l(wint_t value, locale_t locale) noexcept {
    return Classes(value, IsUtf8Locale(locale)) & kAlpha;
}

/**
 * @brief Tests for horizontal spaces.
 * @param value Input wide character or WEOF.
 * @param locale Explicit locale borrowed for this operation.
 * @return Nonzero for a match.
 */
extern "C" int iswblank_l(wint_t value, locale_t locale) noexcept {
    return Classes(value, IsUtf8Locale(locale)) & kBlank;
}

/**
 * @brief Tests for control characters.
 * @param value Input wide character or WEOF.
 * @param locale Explicit locale borrowed for this operation.
 * @return Nonzero for a match.
 */
extern "C" int iswcntrl_l(wint_t value, locale_t locale) noexcept {
    return Classes(value, IsUtf8Locale(locale)) & kCntrl;
}

/**
 * @brief Tests for decimal digits.
 * @param value Input wide character or WEOF.
 * @param locale Explicit locale borrowed for this operation.
 * @return Nonzero for a match.
 */
extern "C" int iswdigit_l(wint_t value, locale_t locale) noexcept {
    return Classes(value, IsUtf8Locale(locale)) & kDigit;
}

/**
 * @brief Tests for printing characters other than spaces.
 * @param value Input wide character or WEOF.
 * @param locale Explicit locale borrowed for this operation.
 * @return Nonzero for a match.
 */
extern "C" int iswgraph_l(wint_t value, locale_t locale) noexcept {
    return Classes(value, IsUtf8Locale(locale)) & kGraph;
}

/**
 * @brief Tests for lowercase letters.
 * @param value Input wide character or WEOF.
 * @param locale Explicit locale borrowed for this operation.
 * @return Nonzero for a match.
 */
extern "C" int iswlower_l(wint_t value, locale_t locale) noexcept {
    return Classes(value, IsUtf8Locale(locale)) & kLower;
}

/**
 * @brief Tests for printing characters.
 * @param value Input wide character or WEOF.
 * @param locale Explicit locale borrowed for this operation.
 * @return Nonzero for a match.
 */
extern "C" int iswprint_l(wint_t value, locale_t locale) noexcept {
    return Classes(value, IsUtf8Locale(locale)) & kPrint;
}

/**
 * @brief Tests for punctuation.
 * @param value Input wide character or WEOF.
 * @param locale Explicit locale borrowed for this operation.
 * @return Nonzero for a match.
 */
extern "C" int iswpunct_l(wint_t value, locale_t locale) noexcept {
    return Classes(value, IsUtf8Locale(locale)) & kPunct;
}

/**
 * @brief Tests for white space.
 * @param value Input wide character or WEOF.
 * @param locale Explicit locale borrowed for this operation.
 * @return Nonzero for a match.
 */
extern "C" int iswspace_l(wint_t value, locale_t locale) noexcept {
    return Classes(value, IsUtf8Locale(locale)) & kSpace;
}

/**
 * @brief Tests for uppercase letters.
 * @param value Input wide character or WEOF.
 * @param locale Explicit locale borrowed for this operation.
 * @return Nonzero for a match.
 */
extern "C" int iswupper_l(wint_t value, locale_t locale) noexcept {
    return Classes(value, IsUtf8Locale(locale)) & kUpper;
}

/**
 * @brief Tests for hexadecimal digits.
 * @param value Input wide character or WEOF.
 * @param locale Explicit locale borrowed for this operation.
 * @return Nonzero for a match.
 */
extern "C" int iswxdigit_l(wint_t value, locale_t locale) noexcept {
    return Classes(value, IsUtf8Locale(locale)) & kXdigit;
}

/**
 * @brief Applies the lowercase mapping.
 * @param value Input wide character or WEOF.
 * @param locale Explicit locale borrowed for this operation.
 * @return Mapped character or the input if unchanged.
 */
extern "C" wint_t towlower_l(wint_t value, locale_t locale) noexcept {
    return Map(value, kToLower, IsUtf8Locale(locale));
}

/**
 * @brief Applies the uppercase mapping.
 * @param value Input wide character or WEOF.
 * @param locale Explicit locale borrowed for this operation.
 * @return Mapped character or the input if unchanged.
 */
extern "C" wint_t towupper_l(wint_t value, locale_t locale) noexcept {
    return Map(value, kToUpper, IsUtf8Locale(locale));
}

/**
 * @brief Looks up a named character class.
 * @param name Portable class name.
 * @param locale Explicit locale borrowed for this operation.
 * @return Class descriptor or zero if unknown.
 */
extern "C" wctype_t wctype_l(const char* name, locale_t locale) noexcept {
    static_cast<void>(locale);
    static constexpr const char* kNames[] = {
        "alnum",
        "alpha",
        "blank",
        "cntrl",
        "digit",
        "graph",
        "lower",
        "print",
        "punct",
        "space",
        "upper",
        "xdigit"};
    wctype_t bit = 1;
    for (const auto* candidate : kNames) {
        if (!strcmp(name, candidate)) {
            return bit;
        }
        bit <<= 1;
    }
    return 0;
}

/**
 * @brief Looks up a named case mapping.
 * @param name Mapping name.
 * @param locale Explicit locale borrowed for this operation.
 * @return Transformation descriptor or zero if unknown.
 */
extern "C" wctrans_t wctrans_l(const char* name, locale_t locale) noexcept {
    static_cast<void>(locale);
    if (!strcmp(name, "tolower")) {
        return kToLower;
    }
    return !strcmp(name, "toupper") ? kToUpper : 0;
}

/**
 * @brief Tests a character against a class descriptor.
 * @param value Input wide character or WEOF.
 * @param descriptor Class obtained from wctype.
 * @param locale Explicit locale borrowed for this operation.
 * @return Nonzero for a match.
 */
extern "C" int iswctype_l(wint_t value, wctype_t descriptor, locale_t locale) noexcept {
    return Classes(value, IsUtf8Locale(locale)) & descriptor;
}

/**
 * @brief Applies a transformation descriptor.
 * @param value Input wide character or WEOF.
 * @param mapping Mapping obtained from wctrans.
 * @param locale Explicit locale borrowed for this operation.
 * @return Mapped character or the original input.
 */
extern "C" wint_t towctrans_l(wint_t value, wctrans_t mapping, locale_t locale) noexcept {
    return Map(value, mapping, IsUtf8Locale(locale));
}
#endif
