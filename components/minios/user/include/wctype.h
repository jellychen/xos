/**
 * @file wctype.h
 * @brief Wide character classification and case conversion.
 */

#ifndef MINIOS_USER_WCTYPE_H
#define MINIOS_USER_WCTYPE_H

#include "user/include/features.h"
#include "user/include/locale-type.h"
#include "user/include/wide-type.h"

/**
 * @brief Descriptor returned by wctype.
 */
typedef unsigned wctype_t;

/**
 * @brief Descriptor returned by wctrans.
 */
typedef unsigned wctrans_t;

MINIOS_POSIX_BEGIN

#if !defined(MINIOS_CONFIGURED) || MINIOS_MODULE_wide
/**
 * @brief Tests for letters or decimal digits.
 * @param value Input wide character or WEOF.
 * @return Nonzero for a match.
 */
int iswalnum(wint_t value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Tests for letters.
 * @param value Input wide character or WEOF.
 * @return Nonzero for a match.
 */
int iswalpha(wint_t value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Tests for horizontal spaces.
 * @param value Input wide character or WEOF.
 * @return Nonzero for a match.
 */
int iswblank(wint_t value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Tests for control characters.
 * @param value Input wide character or WEOF.
 * @return Nonzero for a match.
 */
int iswcntrl(wint_t value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Tests for decimal digits.
 * @param value Input wide character or WEOF.
 * @return Nonzero for a match.
 */
int iswdigit(wint_t value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Tests for printing characters other than spaces.
 * @param value Input wide character or WEOF.
 * @return Nonzero for a match.
 */
int iswgraph(wint_t value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Tests for lowercase letters.
 * @param value Input wide character or WEOF.
 * @return Nonzero for a match.
 */
int iswlower(wint_t value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Tests for printing characters.
 * @param value Input wide character or WEOF.
 * @return Nonzero for a match.
 */
int iswprint(wint_t value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Tests for punctuation.
 * @param value Input wide character or WEOF.
 * @return Nonzero for a match.
 */
int iswpunct(wint_t value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Tests for white space.
 * @param value Input wide character or WEOF.
 * @return Nonzero for a match.
 */
int iswspace(wint_t value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Tests for uppercase letters.
 * @param value Input wide character or WEOF.
 * @return Nonzero for a match.
 */
int iswupper(wint_t value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Tests for hexadecimal digits.
 * @param value Input wide character or WEOF.
 * @return Nonzero for a match.
 */
int iswxdigit(wint_t value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Applies the lowercase mapping.
 * @param value Input wide character or WEOF.
 * @return Mapped character or the input if unchanged.
 */
wint_t towlower(wint_t value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Applies the uppercase mapping.
 * @param value Input wide character or WEOF.
 * @return Mapped character or the input if unchanged.
 */
wint_t towupper(wint_t value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Looks up a named character class.
 * @param name Portable class name.
 * @return Class descriptor or zero if unknown.
 */
wctype_t wctype(const char* name) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Looks up a named case mapping.
 * @param name Mapping name.
 * @return Transformation descriptor or zero if unknown.
 */
wctrans_t wctrans(const char* name) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Tests a character against a class descriptor.
 * @param value Input wide character or WEOF.
 * @param descriptor Class obtained from wctype.
 * @return Nonzero for a match.
 */
int iswctype(wint_t value, wctype_t descriptor) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Applies a transformation descriptor.
 * @param value Input wide character or WEOF.
 * @param mapping Mapping obtained from wctrans.
 * @return Mapped character or the original input.
 */
wint_t towctrans(wint_t value, wctrans_t mapping) MINIOS_POSIX_NOEXCEPT;
#endif

#if !defined(MINIOS_CONFIGURED) || (MINIOS_MODULE_wide && MINIOS_MODULE_locale)
/**
 * @brief Tests for letters or decimal digits.
 * @param value Input wide character or WEOF.
 * @param locale Explicit locale borrowed for this operation.
 * @return Nonzero for a match.
 */
int iswalnum_l(wint_t value, locale_t locale) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Tests for letters.
 * @param value Input wide character or WEOF.
 * @param locale Explicit locale borrowed for this operation.
 * @return Nonzero for a match.
 */
int iswalpha_l(wint_t value, locale_t locale) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Tests for horizontal spaces.
 * @param value Input wide character or WEOF.
 * @param locale Explicit locale borrowed for this operation.
 * @return Nonzero for a match.
 */
int iswblank_l(wint_t value, locale_t locale) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Tests for control characters.
 * @param value Input wide character or WEOF.
 * @param locale Explicit locale borrowed for this operation.
 * @return Nonzero for a match.
 */
int iswcntrl_l(wint_t value, locale_t locale) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Tests for decimal digits.
 * @param value Input wide character or WEOF.
 * @param locale Explicit locale borrowed for this operation.
 * @return Nonzero for a match.
 */
int iswdigit_l(wint_t value, locale_t locale) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Tests for printing characters other than spaces.
 * @param value Input wide character or WEOF.
 * @param locale Explicit locale borrowed for this operation.
 * @return Nonzero for a match.
 */
int iswgraph_l(wint_t value, locale_t locale) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Tests for lowercase letters.
 * @param value Input wide character or WEOF.
 * @param locale Explicit locale borrowed for this operation.
 * @return Nonzero for a match.
 */
int iswlower_l(wint_t value, locale_t locale) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Tests for printing characters.
 * @param value Input wide character or WEOF.
 * @param locale Explicit locale borrowed for this operation.
 * @return Nonzero for a match.
 */
int iswprint_l(wint_t value, locale_t locale) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Tests for punctuation.
 * @param value Input wide character or WEOF.
 * @param locale Explicit locale borrowed for this operation.
 * @return Nonzero for a match.
 */
int iswpunct_l(wint_t value, locale_t locale) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Tests for white space.
 * @param value Input wide character or WEOF.
 * @param locale Explicit locale borrowed for this operation.
 * @return Nonzero for a match.
 */
int iswspace_l(wint_t value, locale_t locale) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Tests for uppercase letters.
 * @param value Input wide character or WEOF.
 * @param locale Explicit locale borrowed for this operation.
 * @return Nonzero for a match.
 */
int iswupper_l(wint_t value, locale_t locale) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Tests for hexadecimal digits.
 * @param value Input wide character or WEOF.
 * @param locale Explicit locale borrowed for this operation.
 * @return Nonzero for a match.
 */
int iswxdigit_l(wint_t value, locale_t locale) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Applies the lowercase mapping.
 * @param value Input wide character or WEOF.
 * @param locale Explicit locale borrowed for this operation.
 * @return Mapped character or the input if unchanged.
 */
wint_t towlower_l(wint_t value, locale_t locale) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Applies the uppercase mapping.
 * @param value Input wide character or WEOF.
 * @param locale Explicit locale borrowed for this operation.
 * @return Mapped character or the input if unchanged.
 */
wint_t towupper_l(wint_t value, locale_t locale) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Looks up a named character class.
 * @param name Portable class name.
 * @param locale Explicit locale borrowed for this operation.
 * @return Class descriptor or zero if unknown.
 */
wctype_t wctype_l(const char* name, locale_t locale) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Looks up a named case mapping.
 * @param name Mapping name.
 * @param locale Explicit locale borrowed for this operation.
 * @return Transformation descriptor or zero if unknown.
 */
wctrans_t wctrans_l(const char* name, locale_t locale) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Tests a character against a class descriptor.
 * @param value Input wide character or WEOF.
 * @param descriptor Class obtained from wctype.
 * @param locale Explicit locale borrowed for this operation.
 * @return Nonzero for a match.
 */
int iswctype_l(wint_t value, wctype_t descriptor, locale_t locale) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Applies a transformation descriptor.
 * @param value Input wide character or WEOF.
 * @param mapping Mapping obtained from wctrans.
 * @param locale Explicit locale borrowed for this operation.
 * @return Mapped character or the original input.
 */
wint_t towctrans_l(wint_t value, wctrans_t mapping, locale_t locale) MINIOS_POSIX_NOEXCEPT;
#endif

MINIOS_POSIX_END

#endif
