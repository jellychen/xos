/**
 * @file wide-type.h
 * @brief Native wide character and end-of-input sentinel.
 */

#ifndef MINIOS_USER_WIDE_TYPE_H
#define MINIOS_USER_WIDE_TYPE_H

/**
 * @brief Promoted wide character type used by the target variadic ABI.
 */
typedef __WINT_TYPE__ wint_t;

#define WEOF ((wint_t) - 1)

#endif
