/**
 * @file format-output.h
 * @brief Destination for formatted output with independent logical and stored lengths.
 */

#ifndef MINIOS_USER_FORMAT_OUTPUT_H
#define MINIOS_USER_FORMAT_OUTPUT_H

#include "user/include/stdio.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief One synchronous formatting operation, owned by the calling thread.
 */
struct FormatOutput {
    /**
     * @brief Optional already locked destination, null for a string.
     */
    FILE* stream_{};

    /**
     * @brief Caller storage or the current allocation for a growing string.
     */
    char* data_{};

    /**
     * @brief Bytes available including the final terminator, zero for count only.
     */
    size_t capacity_{};

    /**
     * @brief True only for an allocation the formatter may resize.
     */
    bool dynamic_{};

    /**
     * @brief Bytes that would be produced without truncation, never exceeding INT_MAX.
     */
    int count_{};

    /**
     * @brief Appends a byte range, including embedded zeros.
     */
    [[nodiscard]] bool Append(const char* bytes, size_t length) noexcept;

    /**
     * @brief Emits a repeated byte without iterating over discarded padding.
     */
    [[nodiscard]] bool Pad(char byte, size_t length) noexcept;

    /**
     * @brief Reserves room for the next span and a terminator, checking the logical count.
     */
    [[nodiscard]] bool Reserve(size_t length) noexcept;

    /**
     * @brief Records a conversion error and marks a stream destination.
     */
    [[nodiscard]] bool Fail(int error) noexcept;
};

/**
 * @brief Writes under the caller's stream lock and cancellation handler.
 */
[[nodiscard]] size_t WriteFormatted(FILE& stream, const char* data, size_t size) noexcept;

/**
 * @brief Renders a single argument list and returns the logical length or -1.
 */
[[nodiscard]] int RenderFormat(FormatOutput& out, const char* format, va_list arguments) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
