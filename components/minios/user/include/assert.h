/**
 * @file assert.h
 * @brief Diagnostics selected at each inclusion by the current NDEBUG definition.
 */

#ifndef MINIOS_USER_ASSERT_H
#define MINIOS_USER_ASSERT_H

#include "user/include/features.h"

#if !defined(MINIOS_CONFIGURED) || MINIOS_MODULE_assertions
/**
 * @brief Reports a failed check on standard error and calls abort.
 * @param expression Original unexpanded condition.
 * @param file Source path supplied by the compiler.
 * @param line Source line of the assertion.
 * @param function Name of the enclosing function.
 */
MINIOS_POSIX_EXTERN MINIOS_POSIX_NORETURN void MiniOSAssertion(
    const char* expression,
    const char* file,
    unsigned    line,
    const char* function) MINIOS_POSIX_NOEXCEPT;
#endif

#if !defined(__cplusplus) && __STDC_VERSION__ < 202311L
#define static_assert _Static_assert
#endif

#endif

/*
 * This section deliberately remains outside the guard. A disabled assertion
 * does not evaluate its argument and cannot introduce a link dependency.
 */
#undef assert
#if defined(NDEBUG)
#define assert(ignore) ((void)0)
#elif !defined(MINIOS_CONFIGURED) || MINIOS_MODULE_assertions
#define assert(expression) \
    ((expression) ? (void)0 : MiniOSAssertion(#expression, __FILE__, __LINE__, __func__))
#endif
