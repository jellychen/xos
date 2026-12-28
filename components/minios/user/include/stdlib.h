/**
 * @file stdlib.h
 * @brief Native integer conversions, heap and pseudoterminal allocation.
 */

#ifndef MINIOS_USER_STDLIB_H
#define MINIOS_USER_STDLIB_H

#include <stddef.h>

#include "user/include/div-result.h"
#include "user/include/ldiv-result.h"
#include "user/include/lldiv-result.h"
#include "user/include/features.h"

MINIOS_POSIX_BEGIN

#if !defined(MINIOS_CONFIGURED) || MINIOS_MODULE_assertions
/**
 * @brief Raises SIGABRT in the calling thread, overriding a blocked or ignored disposition.
 */
MINIOS_POSIX_NORETURN void abort(void) MINIOS_POSIX_NOEXCEPT;
#endif

#if !defined(MINIOS_CONFIGURED) || MINIOS_MODULE_utf8
/**
 * @brief Queries the maximum bytes in one character for the current thread.
 * @return One for the POSIX codeset or four for UTF-8.
 */
size_t MiniOSCharacterBytes(void) MINIOS_POSIX_NOEXCEPT;
#define MB_CUR_MAX (MiniOSCharacterBytes())
#else
#define MB_CUR_MAX ((size_t)1)
#endif

#if !defined(MINIOS_CONFIGURED) || MINIOS_MODULE_multibyte
/**
 * @brief Measures the next complete multibyte character.
 * @param text Input bytes, or null to process a null character without output.
 * @param count Maximum readable bytes.
 * @return Bytes consumed, zero for NUL or a reset, or -1 on failure.
 */
int mblen(const char* text, size_t count) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Converts one complete multibyte character.
 * @param output Optional wide character destination.
 * @param text Input bytes, or null to process a null character without output.
 * @param count Maximum readable bytes.
 * @return Bytes consumed, zero for NUL or a reset, or -1 on failure.
 */
int mbtowc(wchar_t* output, const char* text, size_t count) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Encodes a wide character using the active codeset.
 * @param output Writable bytes, or null to process a null character internally.
 * @param value Character to encode.
 * @return Bytes stored, zero for a reset or -1 with EILSEQ.
 */
int wctomb(char* output, wchar_t value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Converts a string into wide characters.
 * @param output Output buffer, or null for a length query.
 * @param text Null-terminated source.
 * @param capacity Maximum output wide characters, ignored for a length query.
 * @return Output length excluding the terminator or (size_t)-1 with errno set.
 */
size_t mbstowcs(wchar_t* output, const char* text, size_t capacity) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Converts a string into bytes.
 * @param output Output buffer, or null for a length query.
 * @param text Null-terminated source.
 * @param capacity Maximum output bytes, ignored for a length query.
 * @return Output length excluding the terminator or (size_t)-1 with errno set.
 */
size_t wcstombs(char* output, const wchar_t* text, size_t capacity) MINIOS_POSIX_NOEXCEPT;
#endif

#if !defined(MINIOS_CONFIGURED) || MINIOS_MODULE_arithmetic
/**
 * @brief Computes the absolute value of a signed integer.
 * @param value Operand whose magnitude fits the result type.
 * @return Nonnegative magnitude.
 */
int abs(int value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Divides two signed integers with truncation toward zero.
 * @param numerator Dividend with a representable quotient.
 * @param denominator Nonzero divisor.
 * @return Quotient and remainder in native signed units.
 */
div_t div(int numerator, int denominator) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Computes the absolute value of a signed integer.
 * @param value Operand whose magnitude fits the result type.
 * @return Nonnegative magnitude.
 */
long labs(long value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Divides two signed integers with truncation toward zero.
 * @param numerator Dividend with a representable quotient.
 * @param denominator Nonzero divisor.
 * @return Quotient and remainder in native signed units.
 */
ldiv_t ldiv(long numerator, long denominator) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Computes the absolute value of a signed integer.
 * @param value Operand whose magnitude fits the result type.
 * @return Nonnegative magnitude.
 */
long long llabs(long long value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Divides two signed integers with truncation toward zero.
 * @param numerator Dividend with a representable quotient.
 * @param denominator Nonzero divisor.
 * @return Quotient and remainder in native signed units.
 */
lldiv_t lldiv(long long numerator, long long denominator) MINIOS_POSIX_NOEXCEPT;
#endif

/**
 * @brief Parses a long integer in the C locale.
 * @param text Input with optional leading white space and sign.
 * @param end Optional output for the first unconsumed byte.
 * @param base Radix from 2 to 36, or zero for automatic detection.
 * @return Converted value, zero on invalid input or a range limit with ERANGE.
 */
long strtol(const char* text, char** end, int base) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Parses an unsigned long integer in the C locale.
 * @param text Input with optional leading white space and sign.
 * @param end Optional output for the first unconsumed byte.
 * @param base Radix from 2 to 36, or zero for automatic detection.
 * @return Converted value, zero on invalid input or a range limit with ERANGE.
 */
unsigned long strtoul(const char* text, char** end, int base) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Parses a long long integer in the C locale.
 * @param text Input with optional leading white space and sign.
 * @param end Optional output for the first unconsumed byte.
 * @param base Radix from 2 to 36, or zero for automatic detection.
 * @return Converted value, zero on invalid input or a range limit with ERANGE.
 */
long long strtoll(const char* text, char** end, int base) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Parses an unsigned long long integer in the C locale.
 * @param text Input with optional leading white space and sign.
 * @param end Optional output for the first unconsumed byte.
 * @param base Radix from 2 to 36, or zero for automatic detection.
 * @return Converted value, zero on invalid input or a range limit with ERANGE.
 */
unsigned long long strtoull(const char* text, char** end, int base) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Converts a decimal prefix to int.
 * @param text Input string.
 * @return Representable value or zero if no digits were consumed.
 */
int atoi(const char* text) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Converts a decimal prefix to long.
 * @param text Input string.
 * @return Representable value or zero if no digits were consumed.
 */
long atol(const char* text) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Converts a decimal prefix to long long.
 * @param text Input string.
 * @return Representable value or zero if no digits were consumed.
 */
long long atoll(const char* text) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Borrows the current value of a named environment variable.
 */
char* getenv(const char* name) MINIOS_POSIX_NOEXCEPT;
int   setenv(const char* name, const char* value, int overwrite) MINIOS_POSIX_NOEXCEPT;
int   unsetenv(const char* name) MINIOS_POSIX_NOEXCEPT;
int   putenv(char* assignment) MINIOS_POSIX_NOEXCEPT;
int   clearenv(void) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Allocates storage aligned for any fundamental type.
 * @param size Requested bytes.
 * @return Owned memory or null with ENOMEM.
 */
void* malloc(size_t size) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Allocates a zero-filled array, checking the product for overflow.
 * @param count Number of elements.
 * @param size Bytes per element.
 * @return Owned memory or null with ENOMEM.
 */
void* calloc(size_t count, size_t size) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Resizes storage while preserving the old block on allocation failure.
 * @param pointer Original storage or null.
 * @param size New byte count, zero to release a non-null pointer.
 * @return Current storage or null.
 */
void* realloc(void* pointer, size_t size) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Releases storage allocated by any native thread in this process.
 * @param pointer Owned storage or null.
 */
void free(void* pointer) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Allocates an aligned block without changing errno.
 * @param result Updated on success only.
 * @param alignment Power-of-two multiple of pointer size.
 * @param size Requested bytes.
 * @return Zero or a positive error number.
 */
int posix_memalign(void** result, size_t alignment, size_t size) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Allocates storage with a specified alignment.
 * @param alignment Positive power of two.
 * @param size Whole multiple of alignment.
 * @return Owned memory or null with errno set.
 */
void* aligned_alloc(size_t alignment, size_t size) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Trims this thread's page cache without invalidating live allocations.
 */
void MiniOSCollectHeap(void) MINIOS_POSIX_NOEXCEPT;

MINIOS_POSIX_END

#if !defined(MINIOS_CONFIGURED) || MINIOS_MODULE_pty
/**
 * @brief Opens a fresh pseudoterminal master.
 * @param flags File status flags such as O_RDWR and O_NOCTTY.
 * @return Master descriptor or -1 with errno set.
 */
MINIOS_POSIX_EXTERN int posix_openpt(int flags) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Grants the owner read and write access and the group write access to the slave.
 * @param fd Master descriptor.
 * @return Zero or -1 with errno set.
 */
MINIOS_POSIX_EXTERN int grantpt(int fd) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Unlocks a pseudoterminal slave so that it can be opened.
 * @param fd Master descriptor.
 * @return Zero or -1 with errno set.
 */
MINIOS_POSIX_EXTERN int unlockpt(int fd) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Returns the pathname of the master descriptor's slave.
 * @param fd Master descriptor.
 * @param buffer Writable pathname buffer.
 * @param size Buffer bytes.
 * @return Zero or a positive errno value.
 */
MINIOS_POSIX_EXTERN int ptsname_r(int fd, char* buffer, size_t size) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Returns the slave pathname using storage valid until the next call.
 * @param fd Master descriptor.
 * @return Pathname or null with errno set.
 */
MINIOS_POSIX_EXTERN char* ptsname(int fd) MINIOS_POSIX_NOEXCEPT;
#endif

#endif
