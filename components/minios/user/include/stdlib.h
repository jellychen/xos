/**
 * @file stdlib.h
 * @brief Native integer conversions, heap and pseudoterminal allocation.
 */

#ifndef MINIOS_USER_STDLIB_H
#define MINIOS_USER_STDLIB_H

#include <stddef.h>

#include "user/include/features.h"

MINIOS_POSIX_BEGIN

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
