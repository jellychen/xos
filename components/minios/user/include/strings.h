/**
 * @file strings.h
 * @brief Native POSIX byte string interfaces.
 */

#ifndef MINIOS_USER_STRINGS_H
#define MINIOS_USER_STRINGS_H

#include "user/include/features.h"

#include <stddef.h>

MINIOS_POSIX_BEGIN

/**
 * @brief Compares bounded strings with ASCII case folding.
 * @param left First string.
 * @param right Second string.
 * @param count Maximum bytes to inspect.
 * @return Negative, zero or positive according to lexical order.
 */
int strncasecmp(const char* left, const char* right, size_t count) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Compares strings with ASCII case folding.
 * @param left First string.
 * @param right Second string.
 * @return Negative, zero or positive according to lexical order.
 */
int strcasecmp(const char* left, const char* right) MINIOS_POSIX_NOEXCEPT;

MINIOS_POSIX_END

#endif
