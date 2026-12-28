/**
 * @file character.h
 * @brief Single-byte and restartable UTF-8 operations shared by converters and streams.
 */

#ifndef MINIOS_USER_CHARACTER_H
#define MINIOS_USER_CHARACTER_H

#include "user/locale-state.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Result after feeding one source byte to a decoder.
 */
enum class DecodeStatus {
    /**
     * @brief The scalar is available and state returned to initial.
     */
    READY,

    /**
     * @brief A valid prefix needs more continuation bytes.
     */
    PARTIAL,

    /**
     * @brief No scalar can have this prefix.
     */
    INVALID
};

/**
 * @brief Validates each byte immediately, including constrained second bytes.
 * @param state Caller-owned prefix, initially zero.
 * @param byte Next input byte.
 * @param utf8 True to decode UTF-8, false for the POSIX single-byte repertoire.
 * @param scalar Receives the completed character only on success.
 * @return Completion, valid prefix or encoding error.
 */
[[nodiscard]] inline DecodeStatus
Feed(mbstate_t& state, unsigned byte, bool utf8, uint32_t& scalar) noexcept {
    if (!state.remaining_) {
        if (!utf8 || byte < 0x80) {
            scalar = byte;
            return DecodeStatus::READY;
        }
        if (byte < 0xc2 || byte > 0xf4) {
            return DecodeStatus::INVALID;
        }

        /*
         * The leading byte selects both the total length and the number
         * of payload bits which precede the first six-bit continuation.
         */
        state.length_    = byte <= 0xdf ? 2 : byte <= 0xef ? 3 : 4;
        state.remaining_ = state.length_ - 1;
        state.scalar_    = byte & (0x7fU >> state.length_);
        return DecodeStatus::PARTIAL;
    }

    /*
     * Reject overlong forms, surrogate code points and values above
     * U+10FFFF even if this call supplies only the first continuation.
     */
    if ((byte & 0xc0) != 0x80 ||
        (state.remaining_ == state.length_ - 1 &&
         ((state.length_ == 3 &&
           ((state.scalar_ == 0 && byte < 0xa0) || (state.scalar_ == 13 && byte >= 0xa0))) ||
          (state.length_ == 4 &&
           ((state.scalar_ == 0 && byte < 0x90) || (state.scalar_ == 4 && byte >= 0x90)))))) {
        state = {};
        return DecodeStatus::INVALID;
    }
    state.scalar_ = (state.scalar_ << 6) | (byte & 0x3f);
    if (--state.remaining_) {
        return DecodeStatus::PARTIAL;
    }
    scalar = state.scalar_;
    state  = {};
    return DecodeStatus::READY;
}

/**
 * @brief Encodes a scalar only when it is representable in the selected codeset.
 * @param output Storage for the current codeset's maximum character length.
 * @param scalar Wide character, converted to unsigned to reject negative values.
 * @param utf8 True for UTF-8, false for the 256-value POSIX codeset.
 * @return Bytes stored, or zero on failure without changing the output.
 */
[[nodiscard]] inline unsigned Encode(char* output, uint32_t scalar, bool utf8) noexcept {
    if (scalar < 0x80 || (!utf8 && scalar <= 0xff)) {
        output[0] = static_cast<char>(scalar);
        return 1;
    }
    if (!utf8 || scalar > 0x10ffff || (scalar >= 0xd800 && scalar <= 0xdfff)) {
        return 0;
    }
    const unsigned bytes = scalar < 0x800 ? 2 : scalar < 0x10000 ? 3 : 4;
    for (unsigned i = bytes - 1; i; --i) {
        output[i] = static_cast<char>(0x80 | (scalar & 0x3f));
        scalar >>= 6;
    }
    const unsigned prefix = bytes == 2 ? 0xc0 : bytes == 3 ? 0xe0 : 0xf0;
    output[0]             = static_cast<char>(prefix | scalar);
    return bytes;
}

}  // namespace XOS::MiniOS::Detail

#endif
