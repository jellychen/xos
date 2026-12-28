/**
 * @file iconv.h
 * @brief Byte-counted codeset conversion for native C and C++ programs.
 */

#ifndef MINIOS_USER_ICONV_H
#define MINIOS_USER_ICONV_H

#include "user/include/features.h"

#include <stddef.h>

#if !defined(MINIOS_CONFIGURED) || MINIOS_MODULE_iconv

/**
 * @brief Opaque conversion identity. A descriptor belongs to one stream at a time.
 */
typedef size_t iconv_t;

MINIOS_POSIX_BEGIN

/**
 * @brief Opens a stream with independent byte order and substitution policy.
 * @param tocode Destination codeset, with an optional conversion indicator.
 * @param fromcode Source codeset without an indicator.
 * @return Owned descriptor or (iconv_t)-1 with errno set.
 */
iconv_t iconv_open(const char* tocode, const char* fromcode) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Converts complete input characters and advances both byte cursors.
 * @param cd Live descriptor. Serialize its use with other calls on the same stream.
 * @param inbuf Input cursor, null or pointing to null to reset the stream.
 * @param inbytesleft Remaining input bytes, unused for a reset.
 * @param outbuf Output cursor, optional for a reset.
 * @param outbytesleft Remaining output bytes, unused for a reset.
 * @return Number of non-identical characters or (size_t)-1 with errno set.
 */
size_t iconv(
    iconv_t cd, char** inbuf, size_t* inbytesleft, char** outbuf, size_t* outbytesleft)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Releases a conversion descriptor and invalidates its identity.
 * @param cd Descriptor returned by iconv_open.
 * @return Zero on success or minus one with errno set.
 */
int iconv_close(iconv_t cd) MINIOS_POSIX_NOEXCEPT;

MINIOS_POSIX_END

#endif

#endif
