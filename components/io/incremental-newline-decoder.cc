/**
 * @file incremental-newline-decoder.cc
 * @brief Recognizes universal newlines without losing CRLF across chunk boundaries.
 */

#include "incremental-newline-decoder.h"

namespace XOS::IO {

/**
 * @brief Initialize the selected output translation.
 * @param translate Whether to collapse line endings to LF.
 */
IncrementalNewlineDecoder::IncrementalNewlineDecoder(bool translate) noexcept
    : translate_(translate) {
}

/**
 * @brief Classify the incoming chunk and carry trailing CR into the next call.
 * @param input Borrowed input characters.
 * @param final Whether the decoder has reached end of input.
 * @return Normalized or preserved text.
 */
std::u32string IncrementalNewlineDecoder::Decode(std::u32string_view input, bool final) {
    std::u32string output;
    output.reserve(input.size());
    auto pending = pending_cr_;
    auto seen    = newlines_;
    for (const auto point : input) {
        if (pending) {
            const bool pair = point == U'\n';
            seen            = seen | (pair ? NewlineKind::CRLF : NewlineKind::CR);
            output.push_back(translate_ ? U'\n' : U'\r');
            pending = false;
            if (pair) {
                if (!translate_) {
                    output.push_back(U'\n');
                }
                continue;
            }
        }
        if (point == U'\r') {
            pending = true;
            continue;
        }
        if (point == U'\n') {
            seen = seen | NewlineKind::LF;
        }
        output.push_back(point);
    }
    if (final && pending) {
        output.push_back(translate_ ? U'\n' : U'\r');
        seen    = seen | NewlineKind::CR;
        pending = false;
    }
    pending_cr_ = pending;
    newlines_   = seen;
    return output;
}

/**
 * @brief Return the observed newline set.
 * @return Bit set of newline spellings.
 */
NewlineKind IncrementalNewlineDecoder::GetNewlines() const noexcept {
    return newlines_;
}

/**
 * @brief Restore the decoder to its initial input state.
 */
void IncrementalNewlineDecoder::Reset() noexcept {
    pending_cr_ = false;
    newlines_   = NewlineKind::NONE;
}

}  // namespace XOS::IO
