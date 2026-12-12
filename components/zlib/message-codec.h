/**
 * @file message-codec.h
 * @brief Declares whole-message codecs for transports that preserve block boundaries.
 */

#ifndef XOS_ZLIB_MESSAGE_CODEC_H
#define XOS_ZLIB_MESSAGE_CODEC_H

#include "types.h"

#include <optional>
#include <string>

namespace XOS::Zlib::Detail {

/**
 * @brief Stateless operations on a single complete encoded message.
 */
struct MessageCodec {
    /**
     * @brief Encode a borrowed message, optionally favoring speed.
     */
    Buffer (*encode_)(Bytes, bool);

    /**
     * @brief Decode into the destination, or validate and count when it is null.
     */
    std::size_t (*decode_)(Bytes, std::span<std::uint8_t>*, std::size_t);

    /**
     * @brief Optional inexpensive decoded size query.
     */
    std::optional<std::size_t> (*estimate_)(Bytes) noexcept;

    /**
     * @brief Decode to owned bytes.
     * @param input Complete encoded message.
     * @param limit Maximum allowed output size.
     * @return Decoded bytes.
     * @throws std::exception If decoding fails or the result exceeds the limit.
     */
    [[nodiscard]] Buffer End(Bytes input, std::size_t limit) const;

    /**
     * @brief Decode directly to an owned string.
     * @param input Complete encoded message.
     * @param limit Maximum allowed output size.
     * @return Decoded bytes including embedded nulls.
     * @throws std::exception If decoding fails or the result exceeds the limit.
     */
    [[nodiscard]] std::string EndText(Bytes input, std::size_t limit) const;

    /**
     * @brief Decode to disjoint caller storage.
     * @param input Complete encoded message.
     * @param output Writable storage.
     * @return Number of bytes written.
     * @throws std::exception On invalid input, overlap or insufficient capacity.
     */
    [[nodiscard]] std::size_t EndInto(Bytes input, std::span<std::uint8_t> output) const;

    /**
     * @brief Count decoded bytes without retaining the complete result.
     * @param input Complete encoded message.
     * @param limit Maximum allowed output size.
     * @return Exact validated byte count.
     * @throws std::exception On invalid input or an exceeded limit.
     */
    [[nodiscard]] std::size_t MeasureEnd(Bytes input, std::size_t limit) const;
};

/**
 * @brief Standard LZ4 frame operations.
 */
extern const MessageCodec kLz4;

/**
 * @brief LZ4 raw block operations.
 */
extern const MessageCodec kLz4Block;

/**
 * @brief Snappy raw block operations.
 */
extern const MessageCodec kSnappy;

/**
 * @brief LZF raw block operations.
 */
extern const MessageCodec kLzf;

/**
 * @brief Look up a linked whole-message codec.
 * @param format Wire format to query.
 * @return Static operations or null for unavailable and stream-based formats.
 */
[[nodiscard]] const MessageCodec* FindMessageCodec(Format format) noexcept;

/**
 * @brief Require a linked whole-message codec.
 * @param format Wire format to query.
 * @return Borrowed static operations.
 * @throws Error If the codec is disabled or missing.
 */
[[nodiscard]] const MessageCodec& RequireMessageCodec(Format format);

/**
 * @brief Enforce a caller's decoded output limit before writing bytes.
 * @param size Requested output length.
 * @param limit Capacity in bytes.
 * @throws std::length_error If the size exceeds the limit.
 */
void CheckMessageSize(std::size_t size, std::size_t limit);

}  // namespace XOS::Zlib::Detail

#endif
