/**
 * @file incremental-newline-decoder.h
 * @brief Tracks and optionally normalizes line endings across text chunks.
 */

#ifndef NXR_IO_INCREMENTAL_NEWLINE_DECODER_H
#define NXR_IO_INCREMENTAL_NEWLINE_DECODER_H

#include "text-options.h"

#include <string>
#include <string_view>

namespace XOS::IO {

/**
 * @brief Decoder for already-decoded Unicode input with universal newline handling.
 */
class IncrementalNewlineDecoder {
public:

    /**
     * @brief Select whether recognized line endings become LF.
     * @param translate True for normalization, false to preserve the original spelling.
     */
    explicit IncrementalNewlineDecoder(bool translate = true) noexcept;

    /**
     * @brief Decode a text chunk, retaining a trailing CR until LF or end of input is known.
     * @param input Borrowed code points.
     * @param final True when this chunk ends the input.
     * @return Owned output text with the requested newline policy.
     */
    [[nodiscard]] std::u32string Decode(std::u32string_view input, bool final = false);

    /**
     * @brief Query line endings seen since the last reset.
     * @return A bit set of recognized newline spellings.
     */
    [[nodiscard]] NewlineKind GetNewlines() const noexcept;

    /**
     * @brief Discard the pending CR and the observed newline set.
     */
    void Reset() noexcept;

private:

    /**
     * @brief Whether to replace all recognized line endings with one LF.
     */
    bool translate_;

    /**
     * @brief Whether the previous chunk ended with an unclassified CR.
     */
    bool pending_cr_ = false;

    /**
     * @brief Newline spellings observed since construction or reset.
     */
    NewlineKind newlines_ = NewlineKind::NONE;
};

}  // namespace XOS::IO

#endif  // NXR_IO_INCREMENTAL_NEWLINE_DECODER_H
