/**
 * @file locale.h
 * @brief Global and thread-local locale selection and number formatting.
 */

#ifndef MINIOS_USER_LOCALE_H
#define MINIOS_USER_LOCALE_H

#include "user/include/features.h"
#include "user/include/locale-type.h"

#include <stddef.h>

#define LC_ALL 0
#define LC_COLLATE 1
#define LC_CTYPE 2
#define LC_MESSAGES 3
#define LC_MONETARY 4
#define LC_NUMERIC 5
#define LC_TIME 6

#define LC_COLLATE_MASK (1 << LC_COLLATE)
#define LC_CTYPE_MASK (1 << LC_CTYPE)
#define LC_MESSAGES_MASK (1 << LC_MESSAGES)
#define LC_MONETARY_MASK (1 << LC_MONETARY)
#define LC_NUMERIC_MASK (1 << LC_NUMERIC)
#define LC_TIME_MASK (1 << LC_TIME)
#define LC_ALL_MASK                                                                            \
    (LC_COLLATE_MASK | LC_CTYPE_MASK | LC_MESSAGES_MASK | LC_MONETARY_MASK | LC_NUMERIC_MASK | \
     LC_TIME_MASK)
#define LC_GLOBAL_LOCALE ((locale_t) - 1)

/**
 * @brief Numeric and monetary conventions. Empty text and CHAR_MAX mark unavailable fields.
 */
struct lconv {
    /**
     * @brief Radix separator for non-monetary numbers.
     */
    char* decimal_point;

    /**
     * @brief Separator between non-monetary digit groups.
     */
    char* thousands_sep;

    /**
     * @brief Sizes of non-monetary digit groups from right to left.
     */
    char* grouping;

    /**
     * @brief International currency symbol including its separator.
     */
    char* int_curr_symbol;

    /**
     * @brief Local currency symbol.
     */
    char* currency_symbol;

    /**
     * @brief Radix separator for monetary amounts.
     */
    char* mon_decimal_point;

    /**
     * @brief Separator between monetary digit groups.
     */
    char* mon_thousands_sep;

    /**
     * @brief Monetary digit group sizes from right to left.
     */
    char* mon_grouping;

    /**
     * @brief Sign string for nonnegative amounts.
     */
    char* positive_sign;

    /**
     * @brief Sign string for negative amounts.
     */
    char* negative_sign;

    /**
     * @brief Fraction digits in international currency formatting.
     */
    char int_frac_digits;

    /**
     * @brief Fraction digits in local currency formatting.
     */
    char frac_digits;

    /**
     * @brief Whether the symbol precedes nonnegative local amounts.
     */
    char p_cs_precedes;

    /**
     * @brief Spacing rule for nonnegative local amounts.
     */
    char p_sep_by_space;

    /**
     * @brief Sign placement for nonnegative local amounts.
     */
    char p_sign_posn;

    /**
     * @brief Whether the symbol precedes negative local amounts.
     */
    char n_cs_precedes;

    /**
     * @brief Spacing rule for negative local amounts.
     */
    char n_sep_by_space;

    /**
     * @brief Sign placement for negative local amounts.
     */
    char n_sign_posn;

    /**
     * @brief Whether the symbol precedes nonnegative international amounts.
     */
    char int_p_cs_precedes;

    /**
     * @brief Spacing rule for nonnegative international amounts.
     */
    char int_p_sep_by_space;

    /**
     * @brief Sign placement for nonnegative international amounts.
     */
    char int_p_sign_posn;

    /**
     * @brief Whether the symbol precedes negative international amounts.
     */
    char int_n_cs_precedes;

    /**
     * @brief Spacing rule for negative international amounts.
     */
    char int_n_sep_by_space;

    /**
     * @brief Sign placement for negative international amounts.
     */
    char int_n_sign_posn;
};

MINIOS_POSIX_BEGIN

#if !defined(MINIOS_CONFIGURED) || MINIOS_MODULE_locale
/**
 * @brief Changes or queries the process-wide locale.
 * @param category One LC category or LC_ALL.
 * @param name Locale name, empty for environment selection or null to query.
 * @return Borrowed restorable name, or null without changing the global state.
 */
char* setlocale(int category, const char* name) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Returns the conventions of the calling thread.
 * @return Borrowed numeric and monetary conventions.
 */
struct lconv* localeconv(void) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Creates or replaces selected locale categories.
 * @param mask Bitwise union of category masks.
 * @param name Locale name or empty for environment selection.
 * @param base Null to create, or a handle consumed only on success.
 * @return Owned handle, or null with errno set and base unchanged.
 */
locale_t newlocale(int mask, const char* name, locale_t base) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Takes an independent snapshot of a locale.
 * @param locale Borrowed locale handle or LC_GLOBAL_LOCALE.
 * @return Owned handle, or null with errno set.
 */
locale_t duplocale(locale_t locale) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Releases an owned handle after its final use.
 * @param locale Locale no longer selected by any thread.
 */
void freelocale(locale_t locale) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Changes or queries only the calling thread's selection.
 * @param locale Borrowed handle, LC_GLOBAL_LOCALE to follow the process or null to query.
 * @return The previous selection, or LC_GLOBAL_LOCALE when following the process.
 */
locale_t uselocale(locale_t locale) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Queries a locale without changing the current selection.
 * @param category One LC category or LC_ALL.
 * @param locale Borrowed locale handle or LC_GLOBAL_LOCALE.
 * @return Borrowed restorable name or null on an invalid category.
 */
const char* getlocalename_l(int category, locale_t locale) MINIOS_POSIX_NOEXCEPT;
#endif

MINIOS_POSIX_END

#endif
