/**
 * @file uchar.h
 * @brief UTF-16 and UTF-32 conversions with explicit restartable state.
 */

#ifndef MINIOS_USER_UCHAR_H
#define MINIOS_USER_UCHAR_H

#include "user/include/features.h"
#include "user/include/mbstate.h"

#include <stddef.h>
#include <stdint.h>

#ifndef __cplusplus
typedef uint_least16_t char16_t;
typedef uint_least32_t char32_t;
#endif

MINIOS_POSIX_BEGIN

#if !defined(MINIOS_CONFIGURED) || MINIOS_MODULE_multibyte
/**
 * @brief Encodes one char16_t unit.
 * @param output Writable bytes, or null to process a null character internally.
 * @param value Input character unit.
 * @param state Conversion state or null for private state in this thread.
 * @return Bytes written, zero for a leading surrogate, or (size_t)-1 on failure.
 */
size_t c16rtomb(char* output, char16_t value, mbstate_t* state) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Encodes one char32_t unit.
 * @param output Writable bytes, or null to process a null character internally.
 * @param value Input character unit.
 * @param state Conversion state or null for private state in this thread.
 * @return Bytes written, or (size_t)-1 on an encoding error.
 */
size_t c32rtomb(char* output, char32_t value, mbstate_t* state) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Decodes the next char16_t unit.
 * @param output Optional destination for a completed unit.
 * @param text Input bytes, or null to process a null character without output.
 * @param count Maximum readable bytes.
 * @param state Conversion state or null for private state in this thread.
 * @return Bytes consumed, zero for NUL, or negative size codes for error, prefix or low surrogate.
 */
size_t mbrtoc16(char16_t* output, const char* text, size_t count, mbstate_t* state)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Decodes the next char32_t unit.
 * @param output Optional destination for a completed unit.
 * @param text Input bytes, or null to process a null character without output.
 * @param count Maximum readable bytes.
 * @param state Conversion state or null for private state in this thread.
 * @return Bytes consumed, zero for NUL, (size_t)-2 for a prefix or (size_t)-1 on error.
 */
size_t mbrtoc32(char32_t* output, const char* text, size_t count, mbstate_t* state)
    MINIOS_POSIX_NOEXCEPT;
#endif

MINIOS_POSIX_END

#endif
