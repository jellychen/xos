/**
 * @file converter.h
 * @brief Stateful byte-stream conversion shared by iconv and the shell utility.
 */

#ifndef MINIOS_USER_CONVERTER_H
#define MINIOS_USER_CONVERTER_H

#include "user/codeset.h"
#include "user/conversion-policy.h"

#include <stddef.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Conversion state local to a descriptor. No input or output pointer survives a call.
 */
struct Converter {
    /**
     * @brief Source spelling selected at open, restored on reset.
     */
    Codeset source_;

    /**
     * @brief Effective input encoding after optional signature detection.
     */
    Codeset active_;

    /**
     * @brief Output codeset including its signature policy.
     */
    Codeset target_;

    /**
     * @brief Treatment of malformed bytes and unrepresentable characters.
     */
    ConversionPolicy policy_;

    /**
     * @brief True once an output character and any required signature have been committed.
     */
    bool started_;

    /**
     * @brief Configures a reusable converter from the two codeset names.
     * @param tocode Destination name including an optional policy suffix.
     * @param fromcode Source name.
     * @return True if both names and the requested policy are supported.
     */
    [[nodiscard]] bool Open(const char* tocode, const char* fromcode) noexcept;

    /**
     * @brief Forgets signature decisions between independent input streams.
     */
    void Reset() noexcept;

    /**
     * @brief Converts a chunk transactionally, preserving the first unfinished character.
     * @param input First unread input byte, advanced on success or partial progress.
     * @param available Number of input bytes still present.
     * @param output Next available output byte, advanced only by complete encodings.
     * @param space Number of output bytes left.
     * @param damaged Optional utility flag. When present, recover malformed input and record loss.
     * @param final True at end of a utility input file, to recover a trailing partial character.
     * @return Count of non-identical characters, or SIZE_MAX on error with errno set.
     */
    [[nodiscard]] size_t Convert(char*& input, size_t& available, char*& output, size_t& space,
                                 bool* damaged = nullptr, bool final = false) noexcept;
};

/**
 * @brief Enumerates the codeset names accepted by both public interfaces.
 * @param index Zero-based spelling index.
 * @return Stable name or null at the end.
 */
[[nodiscard]] const char* CodesetName(size_t index) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
