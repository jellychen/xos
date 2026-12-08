/**
 * @file message-pack.h
 * @brief Bounded MessagePack primitives for memberlist records.
 */

#ifndef XOS_MEMBERLIST_MESSAGE_PACK_H
#define XOS_MEMBERLIST_MESSAGE_PACK_H

#include "backend-types.h"

#include <cstddef>
#include <span>
#include <string_view>

namespace XOS::Memberlist::Detail {

/**
 * @brief Status of a bounded wire parse.
 */
enum class ParseError {
    NONE,        ///< The requested input was consumed successfully.
    INCOMPLETE,  ///< More bytes are required to parse this frame.
    INVALID,     ///< The frame violates the supported wire format.
};

/**
 * @brief Consumes a bounded MessagePack input without copying individual fields.
 */
class MessagePack {
public:

    /**
     * @brief Creates a parser for a new sequence of fields.
     * @param input Borrowed bytes valid for the lifetime of this parser.
     */
    explicit MessagePack(std::span<const std::uint8_t> input);

    /**
     * @brief Consumes a fixed amount of raw input.
     * @param count Number of bytes.
     * @return Borrowed slice.
     */
    std::span<const std::uint8_t> Take(std::size_t count);

    /**
     * @brief Reads a nonnegative integer in a MessagePack representation.
     * @param maximum Highest accepted value.
     * @return Decoded number.
     */
    std::uint64_t ReadUnsigned(std::uint64_t maximum);

    /**
     * @brief Reads a MessagePack boolean.
     * @return Decoded value.
     */
    bool ReadBool();

    /**
     * @brief Reads MessagePack string, binary, or nil data.
     * @param maximum Highest accepted byte length.
     * @return Borrowed field bytes.
     */
    std::span<const std::uint8_t> ReadBytes(std::size_t maximum);

    /**
     * @brief Reads the header of a named record.
     * @return Count of keys to read.
     */
    unsigned ReadMap();

    /**
     * @brief Skips a single unknown field with a bounded nesting depth.
     * @param depth Current nesting level, initialized to zero.
     */
    void Skip(unsigned depth = 0);

    /**
     * @brief Reads the next byte while retaining any existing parse result.
     * @return Byte value or zero when input is unavailable.
     */
    std::uint8_t ReadByte();

    /**
     * @brief Reports the first decoding error.
     * @return Sticky status of the current frame.
     */
    [[nodiscard]] ParseError Status() const noexcept;

    /**
     * @brief Marks the frame invalid when no earlier error has occurred.
     */
    void Reject() noexcept;

    /**
     * @brief Checks whether the parser has consumed all input.
     * @return True at the end of the input.
     */
    [[nodiscard]] bool IsEmpty() const noexcept;

private:

    /**
     * @brief Reads a raw positive big-endian integer.
     * @param width Number of input bytes, at most eight.
     * @return The decoded input value.
     */
    std::uint64_t ReadBig(unsigned width);

    /**
     * @brief Tracks the unconsumed suffix of the caller-owned input.
     */
    std::span<const std::uint8_t> input_;

    /**
     * @brief First error, which is retained across later field reads.
     */
    ParseError status_ = ParseError::NONE;
};

/**
 * @brief Writes a big-endian field.
 * @param output Append destination.
 * @param value Value to store.
 * @param width Width of the integer, at most eight bytes.
 */
void AppendBig(Bytes& output, std::uint64_t value, unsigned width);

/**
 * @brief Writes a compact MessagePack unsigned integer.
 * @param output Append destination.
 * @param value Nonnegative value.
 */
void WriteUnsigned(Bytes& output, std::uint64_t value);

/**
 * @brief Writes a MessagePack byte field compatible with old raw encoding.
 * @param output Append destination.
 * @param value Source bytes.
 */
void WriteBytes(Bytes& output, std::span<const std::uint8_t> value);

/**
 * @brief Writes a MessagePack key or string field.
 * @param output Append destination.
 * @param value Text stored as bytes.
 */
void WriteText(Bytes& output, std::string_view value);

/**
 * @brief Views byte data as a string without copying it.
 * @param bytes Input bytes.
 * @return String view with the same lifetime as bytes.
 */
std::string_view AsText(std::span<const std::uint8_t> bytes) noexcept;

}

#endif
