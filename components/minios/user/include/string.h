/**
 * @file string.h
 * @brief Native POSIX byte string interfaces.
 */

#ifndef MINIOS_USER_STRING_H
#define MINIOS_USER_STRING_H

#include "user/include/features.h"
#include "user/include/locale-type.h"

#include <stddef.h>

MINIOS_POSIX_BEGIN

/**
 * @brief Copies nonoverlapping byte ranges.
 * @param destination Writable byte range.
 * @param source Readable byte range.
 * @param count Number of bytes.
 * @return Original destination.
 */
void* memcpy(void* destination, const void* source, size_t count) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Fills a range with the low byte of a value.
 * @param destination Writable byte range.
 * @param value Fill byte.
 * @param count Number of bytes.
 * @return Original destination.
 */
void* memset(void* destination, int value, size_t count) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Copies possibly overlapping byte ranges.
 * @param destination Writable byte range.
 * @param source Readable byte range.
 * @param count Number of bytes.
 * @return Original destination.
 */
void* memmove(void* destination, const void* source, size_t count) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Copies disjoint ranges through the first matching byte.
 * @param destination Writable byte range.
 * @param source Readable byte range.
 * @param value Stop byte.
 * @param count Maximum number of bytes.
 * @return Pointer past the copied match or null if absent.
 */
void* memccpy(void* destination, const void* source, int value, size_t count) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Finds a byte in a bounded buffer.
 * @param data Readable input bytes.
 * @param value Byte to locate.
 * @param count Number of bytes.
 * @return Borrowed match or null.
 */
void* memchr(const void* data, int value, size_t count) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Compares two ranges in unsigned byte order.
 * @param left First byte range.
 * @param right Second byte range.
 * @param count Number of bytes.
 * @return First differing byte difference or zero.
 */
int memcmp(const void* left, const void* right, size_t count) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Locates the first occurrence of a binary sequence.
 * @param data Readable search range.
 * @param size Available bytes.
 * @param needle Byte pattern.
 * @param length Pattern bytes.
 * @return Borrowed match, data for an empty pattern or null.
 */
void* memmem(const void* data, size_t size, const void* needle, size_t length)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Measures a bounded string without reading beyond its limit.
 * @param text Readable bytes up to the first NUL or count.
 * @param count Maximum bytes to inspect.
 * @return Length excluding NUL or count.
 */
size_t strnlen(const char* text, size_t count) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Measures a string.
 * @param text NUL-terminated byte string.
 * @return Bytes preceding its terminator.
 */
size_t strlen(const char* text) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Compares bounded strings in unsigned byte order.
 * @param left First string.
 * @param right Second string.
 * @param count Maximum bytes to inspect.
 * @return Negative, zero or positive according to lexical order.
 */
int strncmp(const char* left, const char* right, size_t count) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Compares strings in unsigned byte order.
 * @param left First string.
 * @param right Second string.
 * @return Negative, zero or positive according to lexical order.
 */
int strcmp(const char* left, const char* right) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Searches for the first matching byte including the terminator.
 * @param text NUL-terminated byte string.
 * @param value Byte to locate.
 * @return Borrowed match or null.
 */
char* strchr(const char* text, int value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Searches for the last matching byte including the terminator.
 * @param text NUL-terminated byte string.
 * @param value Byte to locate.
 * @return Borrowed match or null.
 */
char* strrchr(const char* text, int value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Finds the first matching substring.
 * @param text NUL-terminated byte string.
 * @param needle NUL-terminated pattern.
 * @return Borrowed match or null.
 */
char* strstr(const char* text, const char* needle) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Copies a string including the terminator.
 * @param destination Writable output array.
 * @param source Nonoverlapping source string.
 * @return Pointer to the written terminator.
 */
char* stpcpy(char* destination, const char* source) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Copies a string including the terminator.
 * @param destination Writable output array.
 * @param source Nonoverlapping source string.
 * @return Original destination.
 */
char* strcpy(char* destination, const char* source) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Copies a bounded string and zero-pads the unused suffix.
 * @param destination Writable output array.
 * @param source Nonoverlapping source string.
 * @param count Width of the output field in bytes.
 * @return First NUL or one past the field.
 */
char* stpncpy(char* destination, const char* source, size_t count) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Copies a bounded string and zero-pads the unused suffix.
 * @param destination Writable output array.
 * @param source Nonoverlapping source string.
 * @param count Width of the output field in bytes.
 * @return Original destination.
 */
char* strncpy(char* destination, const char* source, size_t count) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Appends a string to a terminated destination.
 * @param destination Writable output array.
 * @param source Nonoverlapping source string.
 * @return Original destination.
 */
char* strcat(char* destination, const char* source) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Appends a bounded field followed by a terminator.
 * @param destination Writable output array.
 * @param source Nonoverlapping source string.
 * @param count Maximum source bytes to append.
 * @return Original destination.
 */
char* strncat(char* destination, const char* source, size_t count) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Copies and terminates whenever space is available.
 * @param destination Writable output array.
 * @param source Nonoverlapping source string.
 * @param capacity Destination size including the terminator.
 * @return Attempted length excluding the terminator.
 */
size_t strlcpy(char* destination, const char* source, size_t capacity) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Appends within the total destination capacity.
 * @param destination Writable output array.
 * @param source Nonoverlapping source string.
 * @param capacity Destination size including the terminator.
 * @return Attempted length excluding the terminator.
 */
size_t strlcat(char* destination, const char* source, size_t capacity) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Counts a prefix of bytes inside the specified set.
 * @param text NUL-terminated byte string.
 * @param set NUL-terminated list of bytes.
 * @return Matching prefix length.
 */
size_t strspn(const char* text, const char* set) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Counts a prefix of bytes outside the specified set.
 * @param text NUL-terminated byte string.
 * @param set NUL-terminated list of bytes.
 * @return Matching prefix length.
 */
size_t strcspn(const char* text, const char* set) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Finds the first input byte from a set.
 * @param text NUL-terminated byte string.
 * @param set NUL-terminated list of bytes.
 * @return Borrowed match or null.
 */
char* strpbrk(const char* text, const char* set) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Splits a mutable string using caller-owned continuation state.
 * @param text New string or null to continue.
 * @param separators Set of delimiter bytes for this call.
 * @param state Private cursor retained by the caller.
 * @return Next nonempty token or null at end.
 */
char* strtok_r(char* text, const char* separators, char** state) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Splits a string using a single process cursor. Serialize concurrent calls.
 * @param text New mutable string or null to continue.
 * @param separators Set of delimiter bytes.
 * @return Borrowed token or null.
 */
char* strtok(char* text, const char* separators) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Compares strings in the native C locale.
 * @param left First string.
 * @param right Second string.
 * @return Sign of the collation difference.
 */
int strcoll(const char* left, const char* right) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Builds the identity collation key for the native C locale.
 * @param destination Writable output array.
 * @param source Nonoverlapping source string.
 * @param capacity Available bytes, zero for a length query.
 * @return Required key length excluding NUL.
 */
size_t strxfrm(char* destination, const char* source, size_t capacity) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Duplicates a string on the native heap.
 * @param text NUL-terminated byte string.
 * @param count Maximum bytes to inspect.
 * @return Owned terminated copy or null with ENOMEM.
 */
char* strndup(const char* text, size_t count) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Duplicates a string on the native heap.
 * @param text NUL-terminated byte string.
 * @return Owned terminated copy or null with ENOMEM.
 */
char* strdup(const char* text) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Looks up the C locale text for an error.
 * @param number Native error number.
 * @return Borrowed read-only description, including a fallback for unknown errors.
 */
char* strerror(int number) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Copies an error description into caller-owned storage.
 * @param number Native error number.
 * @param buffer Writable output array.
 * @param capacity Available bytes including the terminator.
 * @return Zero on success, EINVAL for unknown errors or ERANGE for insufficient space.
 */
int strerror_r(int number, char* buffer, size_t capacity) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Describes a native signal in the C locale.
 * @param number Signal number.
 * @return Borrowed read-only text, including a fallback for unknown signals.
 */
char* strsignal(int number) MINIOS_POSIX_NOEXCEPT;

#if !defined(MINIOS_CONFIGURED) || MINIOS_MODULE_locale
/**
 * @brief Compares strings in the selected locale.
 * @param left First string.
 * @param right Second string.
 * @param locale Explicit locale, borrowed for this call.
 * @return Sign of the collation difference.
 */
int strcoll_l(const char* left, const char* right, locale_t locale) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Builds the identity collation key for the selected locale.
 * @param destination Writable output array.
 * @param source Nonoverlapping source string.
 * @param capacity Available bytes, zero for a length query.
 * @param locale Explicit locale, borrowed for this call.
 * @return Required key length excluding NUL.
 */
size_t strxfrm_l(char* destination, const char* source, size_t capacity, locale_t locale)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Looks up the selected locale text for an error.
 * @param number Native error number.
 * @param locale Explicit locale, borrowed for this call.
 * @return Borrowed read-only description, including a fallback for unknown errors.
 */
char* strerror_l(int number, locale_t locale) MINIOS_POSIX_NOEXCEPT;
#endif

MINIOS_POSIX_END

#endif
