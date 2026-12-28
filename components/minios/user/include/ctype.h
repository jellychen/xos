/**
 * @file ctype.h
 * @brief Byte classification and case conversion in the C locale.
 */

#ifndef MINIOS_USER_CTYPE_H
#define MINIOS_USER_CTYPE_H

#include "user/include/features.h"
#include "user/include/locale-type.h"

MINIOS_POSIX_BEGIN

/**
 * @brief Tests for uppercase letters.
 * @param value Unsigned byte or EOF.
 * @return Nonzero for a match, zero otherwise.
 */
int isupper(int value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Tests for lowercase letters.
 * @param value Unsigned byte or EOF.
 * @return Nonzero for a match, zero otherwise.
 */
int islower(int value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Tests for letters.
 * @param value Unsigned byte or EOF.
 * @return Nonzero for a match, zero otherwise.
 */
int isalpha(int value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Tests for decimal digits.
 * @param value Unsigned byte or EOF.
 * @return Nonzero for a match, zero otherwise.
 */
int isdigit(int value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Tests for letters and decimal digits.
 * @param value Unsigned byte or EOF.
 * @return Nonzero for a match, zero otherwise.
 */
int isalnum(int value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Tests for horizontal blanks.
 * @param value Unsigned byte or EOF.
 * @return Nonzero for a match, zero otherwise.
 */
int isblank(int value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Tests for white space.
 * @param value Unsigned byte or EOF.
 * @return Nonzero for a match, zero otherwise.
 */
int isspace(int value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Tests for control bytes.
 * @param value Unsigned byte or EOF.
 * @return Nonzero for a match, zero otherwise.
 */
int iscntrl(int value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Tests for visible characters.
 * @param value Unsigned byte or EOF.
 * @return Nonzero for a match, zero otherwise.
 */
int isgraph(int value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Tests for printable characters.
 * @param value Unsigned byte or EOF.
 * @return Nonzero for a match, zero otherwise.
 */
int isprint(int value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Tests for punctuation.
 * @param value Unsigned byte or EOF.
 * @return Nonzero for a match, zero otherwise.
 */
int ispunct(int value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Tests for hexadecimal digits.
 * @param value Unsigned byte or EOF.
 * @return Nonzero for a match, zero otherwise.
 */
int isxdigit(int value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Converts a letter to lowercase.
 * @param value Unsigned byte or EOF.
 * @return Mapped letter or the original value if unchanged.
 */
int tolower(int value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Converts a letter to uppercase.
 * @param value Unsigned byte or EOF.
 * @return Mapped letter or the original value if unchanged.
 */
int toupper(int value) MINIOS_POSIX_NOEXCEPT;

#if !defined(MINIOS_CONFIGURED) || MINIOS_MODULE_locale
/**
 * @brief Tests for uppercase letters.
 * @param value Unsigned byte or EOF.
 * @param locale Explicit locale, borrowed for this call.
 * @return Nonzero for a match, zero otherwise.
 */
int isupper_l(int value, locale_t locale) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Tests for lowercase letters.
 * @param value Unsigned byte or EOF.
 * @param locale Explicit locale, borrowed for this call.
 * @return Nonzero for a match, zero otherwise.
 */
int islower_l(int value, locale_t locale) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Tests for letters.
 * @param value Unsigned byte or EOF.
 * @param locale Explicit locale, borrowed for this call.
 * @return Nonzero for a match, zero otherwise.
 */
int isalpha_l(int value, locale_t locale) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Tests for decimal digits.
 * @param value Unsigned byte or EOF.
 * @param locale Explicit locale, borrowed for this call.
 * @return Nonzero for a match, zero otherwise.
 */
int isdigit_l(int value, locale_t locale) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Tests for letters and decimal digits.
 * @param value Unsigned byte or EOF.
 * @param locale Explicit locale, borrowed for this call.
 * @return Nonzero for a match, zero otherwise.
 */
int isalnum_l(int value, locale_t locale) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Tests for horizontal blanks.
 * @param value Unsigned byte or EOF.
 * @param locale Explicit locale, borrowed for this call.
 * @return Nonzero for a match, zero otherwise.
 */
int isblank_l(int value, locale_t locale) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Tests for white space.
 * @param value Unsigned byte or EOF.
 * @param locale Explicit locale, borrowed for this call.
 * @return Nonzero for a match, zero otherwise.
 */
int isspace_l(int value, locale_t locale) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Tests for control bytes.
 * @param value Unsigned byte or EOF.
 * @param locale Explicit locale, borrowed for this call.
 * @return Nonzero for a match, zero otherwise.
 */
int iscntrl_l(int value, locale_t locale) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Tests for visible characters.
 * @param value Unsigned byte or EOF.
 * @param locale Explicit locale, borrowed for this call.
 * @return Nonzero for a match, zero otherwise.
 */
int isgraph_l(int value, locale_t locale) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Tests for printable characters.
 * @param value Unsigned byte or EOF.
 * @param locale Explicit locale, borrowed for this call.
 * @return Nonzero for a match, zero otherwise.
 */
int isprint_l(int value, locale_t locale) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Tests for punctuation.
 * @param value Unsigned byte or EOF.
 * @param locale Explicit locale, borrowed for this call.
 * @return Nonzero for a match, zero otherwise.
 */
int ispunct_l(int value, locale_t locale) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Tests for hexadecimal digits.
 * @param value Unsigned byte or EOF.
 * @param locale Explicit locale, borrowed for this call.
 * @return Nonzero for a match, zero otherwise.
 */
int isxdigit_l(int value, locale_t locale) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Converts a letter to lowercase.
 * @param value Unsigned byte or EOF.
 * @param locale Explicit locale, borrowed for this call.
 * @return Mapped letter or the original value if unchanged.
 */
int tolower_l(int value, locale_t locale) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Converts a letter to uppercase.
 * @param value Unsigned byte or EOF.
 * @param locale Explicit locale, borrowed for this call.
 * @return Mapped letter or the original value if unchanged.
 */
int toupper_l(int value, locale_t locale) MINIOS_POSIX_NOEXCEPT;
#endif

MINIOS_POSIX_END

#endif
