/**
 * @file codeset.h
 * @brief Wire encodings recognized by the native conversion runtime.
 */

#ifndef MINIOS_USER_CODESET_H
#define MINIOS_USER_CODESET_H

namespace XOS::MiniOS::Detail {

/**
 * @brief Stream byte order is independent of the target processor's byte order.
 */
enum class Codeset : unsigned char {
    /**
     * @brief No matching converter name.
     */
    UNKNOWN,

    /**
     * @brief Seven-bit US-ASCII.
     */
    ASCII,

    /**
     * @brief Direct mapping of bytes to the first 256 Unicode characters.
     */
    LATIN1,

    /**
     * @brief Shortest-form UTF-8 with no signature processing.
     */
    UTF8,

    /**
     * @brief UTF-16 with initial signature detection or generation.
     */
    UTF16,

    /**
     * @brief Explicit little-endian UTF-16 code units.
     */
    UTF16LE,

    /**
     * @brief Explicit big-endian UTF-16 code units.
     */
    UTF16BE,

    /**
     * @brief UTF-32 with initial signature detection or generation.
     */
    UTF32,

    /**
     * @brief Explicit little-endian UTF-32 scalar values.
     */
    UTF32LE,

    /**
     * @brief Explicit big-endian UTF-32 scalar values.
     */
    UTF32BE
};

}  // namespace XOS::MiniOS::Detail

#endif
