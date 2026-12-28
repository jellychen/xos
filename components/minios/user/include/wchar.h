/**
 * @file wchar.h
 * @brief Wide character conversion, memory and string interfaces.
 */

#ifndef MINIOS_USER_WCHAR_H
#define MINIOS_USER_WCHAR_H

#include "user/include/features.h"
#include "user/include/mbstate.h"
#include "user/include/locale-type.h"
#include "user/include/wide-type.h"

/**
 * @brief Shared opaque byte and wide stream type.
 */
typedef struct MiniOSFile FILE;
struct tm;

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

MINIOS_POSIX_BEGIN

#if !defined(MINIOS_CONFIGURED) || MINIOS_MODULE_wide_io
/**
 * @brief Queries or establishes a stream orientation.
 * @param stream Open stream, locked internally.
 * @param mode Positive for wide, negative for byte, zero to query.
 * @return Sign of the resulting orientation, zero if still undecided.
 */
int fwide(FILE* stream, int mode) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads a character from a wide stream.
 * @param stream Open stream, locked internally.
 * @return Next character, or WEOF for end of input or error.
 */
wint_t fgetwc(FILE* stream) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads a character from a wide stream.
 * @param stream Open stream, locked internally.
 * @return Next character, or WEOF for end of input or error.
 */
wint_t getwc(FILE* stream) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads a character from standard input.
 * @return Next character, or WEOF for end of input or error.
 */
wint_t getwchar(void) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Writes a character to a wide stream.
 * @param value Character to write.
 * @param stream Open stream, locked internally.
 * @return The written character or WEOF on error.
 */
wint_t fputwc(wchar_t value, FILE* stream) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Writes a character to a wide stream.
 * @param value Character to write.
 * @param stream Open stream, locked internally.
 * @return The written character or WEOF on error.
 */
wint_t putwc(wchar_t value, FILE* stream) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Writes a character to standard output.
 * @param value Character to write.
 * @return The written character or WEOF on error.
 */
wint_t putwchar(wchar_t value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads a wide string through a newline or the destination limit.
 * @param output Destination including space for the terminator.
 * @param size Maximum writable wide elements.
 * @param stream Open stream, locked internally.
 * @return The destination, or null on error or empty end of input.
 */
wchar_t* fgetws(wchar_t* output, int size, FILE* stream) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Writes a wide string without its terminator.
 * @param text Null-terminated input.
 * @param stream Open stream, locked internally.
 * @return Nonnegative on success or -1 on error.
 */
int fputws(const wchar_t* text, FILE* stream) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Returns one character to a wide input stream and clears end of input.
 * @param value Character to push back, excluding WEOF.
 * @param stream Open stream, locked internally.
 * @return The pushed character or WEOF on failure.
 */
wint_t ungetwc(wint_t value, FILE* stream) MINIOS_POSIX_NOEXCEPT;
#endif

#if !defined(MINIOS_CONFIGURED) || (MINIOS_MODULE_wide_io && MINIOS_MODULE_memstream)
/**
 * @brief Opens a growable wide character output stream.
 * @param output Receives the buffer after flush or close. Free it after closing.
 * @param size Receives the published length excluding the final null.
 * @return New stream or null, leaving both outputs unchanged on failure.
 */
FILE* open_wmemstream(wchar_t** output, size_t* size) MINIOS_POSIX_NOEXCEPT;
#endif

#if !defined(MINIOS_CONFIGURED) || MINIOS_MODULE_multibyte
/**
 * @brief Tests whether conversion may begin at a character boundary.
 * @param state Conversion state or null.
 * @return Nonzero for an initial or null state.
 */
int mbsinit(const mbstate_t* state) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Converts a complete single-byte character.
 * @param byte Unsigned input byte or EOF.
 * @return Wide value or WEOF if no single-byte representation exists.
 */
wint_t btowc(int byte) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Selects the single byte encoding a wide character.
 * @param value Wide character or WEOF.
 * @return Unsigned byte or EOF when the encoding needs a different length.
 */
int wctob(wint_t value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Measures one restartable character.
 * @param text Input bytes, or null to process a null character without output.
 * @param count Maximum readable bytes.
 * @param state Conversion state or null for private state in this thread.
 * @return Bytes consumed, zero for NUL, (size_t)-2 for a prefix or (size_t)-1 on error.
 */
size_t mbrlen(const char* text, size_t count, mbstate_t* state) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Decodes the next wchar_t unit.
 * @param output Optional destination for a completed unit.
 * @param text Input bytes, or null to process a null character without output.
 * @param count Maximum readable bytes.
 * @param state Conversion state or null for private state in this thread.
 * @return Bytes consumed, zero for NUL, (size_t)-2 for a prefix or (size_t)-1 on error.
 */
size_t mbrtowc(wchar_t* output, const char* text, size_t count, mbstate_t* state)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Encodes one wchar_t unit.
 * @param output Writable bytes, or null to process a null character internally.
 * @param value Input character unit.
 * @param state Conversion state or null for private state in this thread.
 * @return Bytes written, or (size_t)-1 on an encoding error.
 */
size_t wcrtomb(char* output, wchar_t value, mbstate_t* state) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Converts a string into wide characters.
 * @param output Output buffer, or null for a length query.
 * @param source Input pointer updated after producing output, null on complete conversion.
 * @param capacity Maximum output wide characters, ignored for a length query.
 * @param state Conversion state or null for private state in this thread.
 * @return Output length excluding the terminator or (size_t)-1 with errno set.
 */
size_t mbsrtowcs(wchar_t* output, const char** source, size_t capacity, mbstate_t* state)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Converts a string into wide characters.
 * @param output Output buffer, or null for a length query.
 * @param source Input pointer updated after producing output, null on complete conversion.
 * @param available Maximum input bytes.
 * @param capacity Maximum output wide characters, ignored for a length query.
 * @param state Conversion state or null for private state in this thread.
 * @return Output length excluding the terminator or (size_t)-1 with errno set.
 */
size_t mbsnrtowcs(
    wchar_t*     output,
    const char** source,
    size_t       available,
    size_t       capacity,
    mbstate_t*   state) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Converts a string into bytes.
 * @param output Output buffer, or null for a length query.
 * @param source Input pointer updated after producing output, null on complete conversion.
 * @param capacity Maximum output bytes, ignored for a length query.
 * @param state Conversion state or null for private state in this thread.
 * @return Output length excluding the terminator or (size_t)-1 with errno set.
 */
size_t wcsrtombs(char* output, const wchar_t** source, size_t capacity, mbstate_t* state)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Converts a string into bytes.
 * @param output Output buffer, or null for a length query.
 * @param source Input pointer updated after producing output, null on complete conversion.
 * @param available Maximum input wide characters.
 * @param capacity Maximum output bytes, ignored for a length query.
 * @param state Conversion state or null for private state in this thread.
 * @return Output length excluding the terminator or (size_t)-1 with errno set.
 */
size_t wcsnrtombs(
    char*           output,
    const wchar_t** source,
    size_t          available,
    size_t          capacity,
    mbstate_t*      state) MINIOS_POSIX_NOEXCEPT;
#endif

#if !defined(MINIOS_CONFIGURED) || MINIOS_MODULE_wide
/**
 * @brief Copies non-overlapping arrays.
 * @param output Destination array.
 * @param source Source array.
 * @param count Number of wide characters.
 * @return The destination.
 */
wchar_t* wmemcpy(wchar_t* output, const wchar_t* source, size_t count) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Moves possibly overlapping arrays.
 * @param output Destination array.
 * @param source Source array.
 * @param count Number of wide characters.
 * @return The destination.
 */
wchar_t* wmemmove(wchar_t* output, const wchar_t* source, size_t count) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Fills a wide array.
 * @param output Destination array.
 * @param value Character value.
 * @param count Number of wide characters.
 * @return The destination.
 */
wchar_t* wmemset(wchar_t* output, wchar_t value, size_t count) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Searches an array including embedded nulls.
 * @param source Source array.
 * @param value Character value.
 * @param count Number of wide characters.
 * @return First occurrence or null.
 */
wchar_t* wmemchr(const wchar_t* source, wchar_t value, size_t count) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Counts characters before the terminator.
 * @param text Input wide string.
 * @return String length in wide characters.
 */
size_t wcslen(const wchar_t* text) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Measures a bounded string.
 * @param text Input wide string.
 * @param limit Maximum number of wide characters to examine.
 * @return Length excluding the terminator, capped at limit.
 */
size_t wcsnlen(const wchar_t* text, size_t limit) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Compares wide strings.
 * @param left First input.
 * @param right Second input.
 * @return Negative, zero or positive according to the first difference.
 */
int wcscmp(const wchar_t* left, const wchar_t* right) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Compares wide strings.
 * @param left First input.
 * @param right Second input.
 * @param limit Maximum number of wide characters to examine.
 * @return Negative, zero or positive according to the first difference.
 */
int wcsncmp(const wchar_t* left, const wchar_t* right, size_t limit) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Compares wide memory including embedded nulls.
 * @param left First input.
 * @param right Second input.
 * @param count Number of wide characters.
 * @return Negative, zero or positive according to the first difference.
 */
int wmemcmp(const wchar_t* left, const wchar_t* right, size_t count) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Compares wide strings ignoring case.
 * @param left First input.
 * @param right Second input.
 * @return Negative, zero or positive according to the first difference.
 */
int wcscasecmp(const wchar_t* left, const wchar_t* right) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Compares wide strings ignoring case.
 * @param left First input.
 * @param right Second input.
 * @param limit Maximum number of wide characters to examine.
 * @return Negative, zero or positive according to the first difference.
 */
int wcsncasecmp(const wchar_t* left, const wchar_t* right, size_t limit) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Compares strings in native collation order.
 * @param left First input.
 * @param right Second input.
 * @return Negative, zero or positive according to the first difference.
 */
int wcscoll(const wchar_t* left, const wchar_t* right) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Copies a wide string including the terminator.
 * @param output Destination array.
 * @param source Source array.
 * @return First null or one past the written array.
 */
wchar_t* wcpcpy(wchar_t* output, const wchar_t* source) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Copies a wide string and pads any remaining elements with nulls.
 * @param output Destination array.
 * @param source Source array.
 * @param count Number of wide characters.
 * @return First null or one past the written array.
 */
wchar_t* wcpncpy(wchar_t* output, const wchar_t* source, size_t count) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Copies a wide string including the terminator.
 * @param output Destination array.
 * @param source Source array.
 * @return The destination.
 */
wchar_t* wcscpy(wchar_t* output, const wchar_t* source) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Copies a wide string and pads any remaining elements with nulls.
 * @param output Destination array.
 * @param source Source array.
 * @param count Number of wide characters.
 * @return The destination.
 */
wchar_t* wcsncpy(wchar_t* output, const wchar_t* source, size_t count) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Appends the complete source string.
 * @param output Destination array.
 * @param source Source array.
 * @return The destination.
 */
wchar_t* wcscat(wchar_t* output, const wchar_t* source) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Appends at most limit characters and terminates the result.
 * @param output Destination array.
 * @param source Source array.
 * @param limit Maximum number of wide characters to examine.
 * @return The destination.
 */
wchar_t* wcsncat(wchar_t* output, const wchar_t* source, size_t limit) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Copies as much as fits and terminates a nonempty destination.
 * @param output Destination array.
 * @param source Source array.
 * @param capacity Destination capacity in wide characters including the terminator.
 * @return Full source length, excluding the terminator.
 */
size_t wcslcpy(wchar_t* output, const wchar_t* source, size_t capacity) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Appends within the total capacity of a bounded string.
 * @param output Destination array.
 * @param source Source array.
 * @param capacity Destination capacity in wide characters including the terminator.
 * @return Attempted length using the bounded initial destination length.
 */
size_t wcslcat(wchar_t* output, const wchar_t* source, size_t capacity) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Duplicates a wide string in owned storage.
 * @param text Input wide string.
 * @return A copy for free, or null with ENOMEM.
 */
wchar_t* wcsdup(const wchar_t* text) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Forms a character-order sort key in either native locale.
 * @param output Destination array.
 * @param source Source array.
 * @param capacity Destination capacity in wide characters including the terminator.
 * @return Required length excluding the terminator.
 */
size_t wcsxfrm(wchar_t* output, const wchar_t* source, size_t capacity) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Finds a character including the terminator.
 * @param text Input wide string.
 * @param value Character value.
 * @return First occurrence or null.
 */
wchar_t* wcschr(const wchar_t* text, wchar_t value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Finds the last occurrence including the terminator.
 * @param text Input wide string.
 * @param value Character value.
 * @return Last occurrence or null.
 */
wchar_t* wcsrchr(const wchar_t* text, wchar_t value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Counts leading characters within the set.
 * @param text Input wide string.
 * @param characters Set of characters to test.
 * @return Matching prefix length.
 */
size_t wcsspn(const wchar_t* text, const wchar_t* characters) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Counts leading characters outside the set.
 * @param text Input wide string.
 * @param characters Set of characters to test.
 * @return Matching prefix length.
 */
size_t wcscspn(const wchar_t* text, const wchar_t* characters) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Searches for any character in a set.
 * @param text Input wide string.
 * @param characters Set of characters to test.
 * @return First matching position or null.
 */
wchar_t* wcspbrk(const wchar_t* text, const wchar_t* characters) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Locates a wide substring.
 * @param text Input wide string.
 * @param pattern Substring sought.
 * @return First match, the start for an empty pattern or null.
 */
wchar_t* wcsstr(const wchar_t* text, const wchar_t* pattern) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Splits a writable string using caller-owned continuation state.
 * @param text New input, or null to continue.
 * @param characters Set of characters to test.
 * @param state Next position retained across calls.
 * @return Next token or null when exhausted.
 */
wchar_t* wcstok(wchar_t* text, const wchar_t* characters, wchar_t** state) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Parses a long integer from a wide string.
 * @param text Input wide string.
 * @param end Optional position of first unconsumed character.
 * @param base Radix from 2 to 36 or zero for detection.
 * @return Value or saturated limit with ERANGE.
 */
long wcstol(const wchar_t* text, wchar_t** end, int base) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Parses a unsigned long integer from a wide string.
 * @param text Input wide string.
 * @param end Optional position of first unconsumed character.
 * @param base Radix from 2 to 36 or zero for detection.
 * @return Value or saturated limit with ERANGE.
 */
unsigned long wcstoul(const wchar_t* text, wchar_t** end, int base) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Parses a long long integer from a wide string.
 * @param text Input wide string.
 * @param end Optional position of first unconsumed character.
 * @param base Radix from 2 to 36 or zero for detection.
 * @return Value or saturated limit with ERANGE.
 */
long long wcstoll(const wchar_t* text, wchar_t** end, int base) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Parses a unsigned long long integer from a wide string.
 * @param text Input wide string.
 * @param end Optional position of first unconsumed character.
 * @param base Radix from 2 to 36 or zero for detection.
 * @return Value or saturated limit with ERANGE.
 */
unsigned long long wcstoull(const wchar_t* text, wchar_t** end, int base) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Measures one character in terminal columns.
 * @param value Character value.
 * @return Column count, zero for NUL or -1 for nonprinting input.
 */
int wcwidth(wchar_t value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Totals terminal columns without reading past a bounded string.
 * @param text Input wide string.
 * @param limit Maximum number of wide characters to examine.
 * @return Column count or -1 if a character is nonprinting or the sum overflows.
 */
int wcswidth(const wchar_t* text, size_t limit) MINIOS_POSIX_NOEXCEPT;
#endif

#if !defined(MINIOS_CONFIGURED) || (MINIOS_MODULE_wide && MINIOS_MODULE_locale)
/**
 * @brief Compares wide strings ignoring case.
 * @param left First input.
 * @param right Second input.
 * @param locale Explicit locale borrowed for this operation.
 * @return Negative, zero or positive according to the first difference.
 */
int wcscasecmp_l(const wchar_t* left, const wchar_t* right, locale_t locale) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Compares wide strings ignoring case.
 * @param left First input.
 * @param right Second input.
 * @param limit Maximum number of wide characters to examine.
 * @param locale Explicit locale borrowed for this operation.
 * @return Negative, zero or positive according to the first difference.
 */
int wcsncasecmp_l(const wchar_t* left, const wchar_t* right, size_t limit, locale_t locale)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Compares strings in native collation order.
 * @param left First input.
 * @param right Second input.
 * @param locale Explicit locale borrowed for this operation.
 * @return Negative, zero or positive according to the first difference.
 */
int wcscoll_l(const wchar_t* left, const wchar_t* right, locale_t locale) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Forms a character-order sort key in either native locale.
 * @param output Destination array.
 * @param source Source array.
 * @param capacity Destination capacity in wide characters including the terminator.
 * @param locale Explicit locale borrowed for this operation.
 * @return Required length excluding the terminator.
 */
size_t wcsxfrm_l(wchar_t* output, const wchar_t* source, size_t capacity, locale_t locale)
    MINIOS_POSIX_NOEXCEPT;
#endif

MINIOS_POSIX_END

#endif
