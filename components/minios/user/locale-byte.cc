/**
 * @file locale-byte.cc
 * @brief Locale-aware byte operations for the native encodings.
 */

#include "user/include/ctype.h"
#include "user/include/string.h"
#include "user/include/strings.h"

/*
 * Both locales use the same portable byte classes, bytewise collation
 * and diagnostic strings. Explicit calls never install a temporary locale.
 */

/**
 * @brief Tests for uppercase letters.
 * @param value Unsigned byte or EOF.
 * @param locale Explicit locale, borrowed for this call.
 * @return Nonzero for a match, zero otherwise.
 */
extern "C" int isupper_l(int value, locale_t locale) noexcept {
    static_cast<void>(locale);
    return isupper(value);
}

/**
 * @brief Tests for lowercase letters.
 * @param value Unsigned byte or EOF.
 * @param locale Explicit locale, borrowed for this call.
 * @return Nonzero for a match, zero otherwise.
 */
extern "C" int islower_l(int value, locale_t locale) noexcept {
    static_cast<void>(locale);
    return islower(value);
}

/**
 * @brief Tests for letters.
 * @param value Unsigned byte or EOF.
 * @param locale Explicit locale, borrowed for this call.
 * @return Nonzero for a match, zero otherwise.
 */
extern "C" int isalpha_l(int value, locale_t locale) noexcept {
    static_cast<void>(locale);
    return isalpha(value);
}

/**
 * @brief Tests for decimal digits.
 * @param value Unsigned byte or EOF.
 * @param locale Explicit locale, borrowed for this call.
 * @return Nonzero for a match, zero otherwise.
 */
extern "C" int isdigit_l(int value, locale_t locale) noexcept {
    static_cast<void>(locale);
    return isdigit(value);
}

/**
 * @brief Tests for letters and decimal digits.
 * @param value Unsigned byte or EOF.
 * @param locale Explicit locale, borrowed for this call.
 * @return Nonzero for a match, zero otherwise.
 */
extern "C" int isalnum_l(int value, locale_t locale) noexcept {
    static_cast<void>(locale);
    return isalnum(value);
}

/**
 * @brief Tests for horizontal blanks.
 * @param value Unsigned byte or EOF.
 * @param locale Explicit locale, borrowed for this call.
 * @return Nonzero for a match, zero otherwise.
 */
extern "C" int isblank_l(int value, locale_t locale) noexcept {
    static_cast<void>(locale);
    return isblank(value);
}

/**
 * @brief Tests for white space.
 * @param value Unsigned byte or EOF.
 * @param locale Explicit locale, borrowed for this call.
 * @return Nonzero for a match, zero otherwise.
 */
extern "C" int isspace_l(int value, locale_t locale) noexcept {
    static_cast<void>(locale);
    return isspace(value);
}

/**
 * @brief Tests for control bytes.
 * @param value Unsigned byte or EOF.
 * @param locale Explicit locale, borrowed for this call.
 * @return Nonzero for a match, zero otherwise.
 */
extern "C" int iscntrl_l(int value, locale_t locale) noexcept {
    static_cast<void>(locale);
    return iscntrl(value);
}

/**
 * @brief Tests for visible characters.
 * @param value Unsigned byte or EOF.
 * @param locale Explicit locale, borrowed for this call.
 * @return Nonzero for a match, zero otherwise.
 */
extern "C" int isgraph_l(int value, locale_t locale) noexcept {
    static_cast<void>(locale);
    return isgraph(value);
}

/**
 * @brief Tests for printable characters.
 * @param value Unsigned byte or EOF.
 * @param locale Explicit locale, borrowed for this call.
 * @return Nonzero for a match, zero otherwise.
 */
extern "C" int isprint_l(int value, locale_t locale) noexcept {
    static_cast<void>(locale);
    return isprint(value);
}

/**
 * @brief Tests for punctuation.
 * @param value Unsigned byte or EOF.
 * @param locale Explicit locale, borrowed for this call.
 * @return Nonzero for a match, zero otherwise.
 */
extern "C" int ispunct_l(int value, locale_t locale) noexcept {
    static_cast<void>(locale);
    return ispunct(value);
}

/**
 * @brief Tests for hexadecimal digits.
 * @param value Unsigned byte or EOF.
 * @param locale Explicit locale, borrowed for this call.
 * @return Nonzero for a match, zero otherwise.
 */
extern "C" int isxdigit_l(int value, locale_t locale) noexcept {
    static_cast<void>(locale);
    return isxdigit(value);
}

/**
 * @brief Converts a letter to lowercase.
 * @param value Unsigned byte or EOF.
 * @param locale Explicit locale, borrowed for this call.
 * @return Mapped letter or the original value if unchanged.
 */
extern "C" int tolower_l(int value, locale_t locale) noexcept {
    static_cast<void>(locale);
    return tolower(value);
}

/**
 * @brief Converts a letter to uppercase.
 * @param value Unsigned byte or EOF.
 * @param locale Explicit locale, borrowed for this call.
 * @return Mapped letter or the original value if unchanged.
 */
extern "C" int toupper_l(int value, locale_t locale) noexcept {
    static_cast<void>(locale);
    return toupper(value);
}

/**
 * @brief Compares strings in the selected locale.
 * @param left First string.
 * @param right Second string.
 * @param locale Explicit locale, borrowed for this call.
 * @return Sign of the collation difference.
 */
extern "C" int strcoll_l(const char* left, const char* right, locale_t locale) noexcept {
    static_cast<void>(locale);
    return strcoll(left, right);
}

/**
 * @brief Builds the identity collation key for the selected locale.
 * @param destination Writable output array.
 * @param source Nonoverlapping source string.
 * @param capacity Available bytes, zero for a length query.
 * @param locale Explicit locale, borrowed for this call.
 * @return Required key length excluding NUL.
 */
extern "C" size_t
strxfrm_l(char* destination, const char* source, size_t capacity, locale_t locale) noexcept {
    static_cast<void>(locale);
    return strxfrm(destination, source, capacity);
}

/**
 * @brief Looks up the selected locale text for an error.
 * @param number Native error number.
 * @param locale Explicit locale, borrowed for this call.
 * @return Borrowed read-only description, including a fallback for unknown errors.
 */
extern "C" char* strerror_l(int number, locale_t locale) noexcept {
    static_cast<void>(locale);
    return strerror(number);
}

/**
 * @brief Compares bounded strings with ASCII case folding.
 * @param left First string.
 * @param right Second string.
 * @param count Maximum bytes to inspect.
 * @param locale Explicit locale, borrowed for this call.
 * @return Negative, zero or positive according to lexical order.
 */
extern "C" int
strncasecmp_l(const char* left, const char* right, size_t count, locale_t locale) noexcept {
    static_cast<void>(locale);
    return strncasecmp(left, right, count);
}

/**
 * @brief Compares strings with ASCII case folding.
 * @param left First string.
 * @param right Second string.
 * @param locale Explicit locale, borrowed for this call.
 * @return Negative, zero or positive according to lexical order.
 */
extern "C" int strcasecmp_l(const char* left, const char* right, locale_t locale) noexcept {
    static_cast<void>(locale);
    return strcasecmp(left, right);
}
