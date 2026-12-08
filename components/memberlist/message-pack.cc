/**
 * @file message-pack.cc
 * @brief Implements the MessagePack subset used by the memberlist wire format.
 */

#include "message-pack.h"

#include <limits>

namespace XOS::Memberlist::Detail {

/**
 * @brief Starts decoding from the first byte of a frame.
 * @param input Borrowed wire bytes.
 */
MessagePack::MessagePack(std::span<const std::uint8_t> input) : input_(input) {
}

/**
 * @brief Advances the cursor only when the next field is complete.
 * @param count Requested bytes.
 * @return View of the consumed bytes.
 */
std::span<const std::uint8_t> MessagePack::Take(std::size_t count) {
    if (status_ != ParseError::NONE) {
        return {};
    }
    if (count > input_.size()) {
        status_ = ParseError::INCOMPLETE;
        return {};
    }
    const auto field = input_.first(count);
    input_           = input_.subspan(count);
    return field;
}

/**
 * @brief Reads a raw integer in network order.
 * @param width Integer width in bytes.
 * @return Decoded integer.
 */
std::uint64_t MessagePack::ReadBig(unsigned width) {
    std::uint64_t value = 0;
    for (const auto byte : Take(width)) {
        value = (value << 8) | byte;
    }
    return value;
}

/**
 * @brief Reads a nonnegative integer using either MessagePack integer family.
 * @param maximum Largest permitted decoded value.
 * @return The value of the field.
 */
std::uint64_t MessagePack::ReadUnsigned(std::uint64_t maximum) {
    const auto    tag   = ReadByte();
    std::uint64_t value = tag;
    if (tag >= 0xcc && tag <= 0xd3) {
        const unsigned width = 1U << ((tag - 0xcc) % 4);
        value                = ReadBig(width);
        if (tag >= 0xd0 && (value >> (width * 8 - 1)) != 0) {
            Reject();
        }
    } else if (tag >= 0x80) {
        Reject();
    }
    if (value > maximum) {
        Reject();
    }
    return value;
}

/**
 * @brief Reads a MessagePack true or false marker.
 * @return Decoded boolean.
 */
bool MessagePack::ReadBool() {
    const auto tag = ReadByte();
    if (tag != 0xc2 && tag != 0xc3) {
        Reject();
    }
    return tag == 0xc3;
}

/**
 * @brief Decodes a raw or binary field, accepting nil as empty.
 * @param maximum Largest acceptable payload in bytes.
 * @return View of the payload within the input.
 */
std::span<const std::uint8_t> MessagePack::ReadBytes(std::size_t maximum) {
    const auto    tag    = ReadByte();
    std::uint64_t length = 0;
    if (tag >= 0xa0 && tag <= 0xbf) {
        length = tag & 31;
    } else if (tag >= 0xc4 && tag <= 0xc6) {
        length = ReadBig(1U << (tag - 0xc4));
    } else if (tag >= 0xd9 && tag <= 0xdb) {
        length = ReadBig(1U << (tag - 0xd9));
    } else if (tag != 0xc0) {
        Reject();
    }
    if (length > maximum) {
        Reject();
    }
    return Take(static_cast<std::size_t>(length));
}

/**
 * @brief Decodes a named-structure header with a small field-count limit.
 * @return Number of key-value pairs.
 */
unsigned MessagePack::ReadMap() {
    const auto    tag   = ReadByte();
    std::uint64_t count = 0;
    if (tag >= 0x80 && tag <= 0x8f) {
        count = tag & 15;
    } else if (tag == 0xde || tag == 0xdf) {
        count = ReadBig(tag == 0xde ? 2 : 4);
    } else {
        Reject();
    }
    if (count > 64) {
        Reject();
    }
    return static_cast<unsigned>(count);
}

/**
 * @brief Advances past an extension field without interpreting its content.
 * @param depth Recursion depth for nested fields.
 */
void MessagePack::Skip(unsigned depth) {
    if (status_ != ParseError::NONE) {
        return;
    }
    if (IsEmpty()) {
        status_ = ParseError::INCOMPLETE;
        return;
    }
    if (depth >= 16) {
        Reject();
        return;
    }
    const auto next = input_.front();
    if ((next >= 0xa0 && next <= 0xbf) || (next >= 0xc4 && next <= 0xc6) ||
        (next >= 0xd9 && next <= 0xdb)) {
        ReadBytes(std::numeric_limits<std::uint32_t>::max());
        return;
    }
    const auto tag = ReadByte();
    if (tag < 0x80 || tag >= 0xe0 || tag == 0xc0 || tag == 0xc2 || tag == 0xc3) {
        return;
    }

    // The only recursive encodings are arrays and maps.
    std::uint64_t items = 0;
    if (tag >= 0x80 && tag <= 0x9f) {
        items = (tag & 15) * (tag < 0x90 ? 2 : 1);
    } else if (tag >= 0xdc && tag <= 0xdf) {
        items = ReadBig((tag & 1) != 0 ? 4 : 2) * (tag >= 0xde ? 2 : 1);
    } else if (tag >= 0xcc && tag <= 0xd3) {
        Take(1U << ((tag - 0xcc) % 4));
    } else if (tag == 0xca || tag == 0xcb) {
        Take(tag == 0xca ? 4 : 8);
    } else if (tag >= 0xd4 && tag <= 0xd8) {
        Take(1 + (1U << (tag - 0xd4)));
    } else if (tag >= 0xc7 && tag <= 0xc9) {
        const auto count = ReadBig(1U << (tag - 0xc7));
        Take(1);
        Take(static_cast<std::size_t>(count));
    } else {
        Reject();
        return;
    }
    if (items > 65536) {
        Reject();
        return;
    }
    for (std::uint64_t index = 0; index < items && status_ == ParseError::NONE; ++index) {
        Skip(depth + 1);
    }
}

/**
 * @brief Safely retrieves a single byte before decoding a tag.
 * @return The next byte, or zero if the parser status indicates failure.
 */
std::uint8_t MessagePack::ReadByte() {
    const auto byte = Take(1);
    return byte.empty() ? 0 : byte.front();
}

/**
 * @brief Reports whether parsing was incomplete, invalid, or successful.
 * @return First observed error or NONE.
 */
ParseError MessagePack::Status() const noexcept {
    return status_;
}

/**
 * @brief Marks a syntactically invalid frame without masking truncation.
 */
void MessagePack::Reject() noexcept {
    if (status_ == ParseError::NONE) {
        status_ = ParseError::INVALID;
    }
}

/**
 * @brief Reports whether more fields are present.
 * @return True when the cursor is at the end of the view.
 */
bool MessagePack::IsEmpty() const noexcept {
    return input_.empty();
}

/**
 * @brief Writes the low bytes of an integer in network order.
 * @param output Append destination.
 * @param value Input field value.
 * @param width Desired field width.
 */
void AppendBig(Bytes& output, std::uint64_t value, unsigned width) {
    while (width > 0) {
        --width;
        output.push_back(static_cast<std::uint8_t>(value >> (8 * width)));
    }
}

/**
 * @brief Writes an unsigned MessagePack number at its shortest width.
 * @param output Append destination.
 * @param value Input number.
 */
void WriteUnsigned(Bytes& output, std::uint64_t value) {
    if (value <= 127) {
        output.push_back(static_cast<std::uint8_t>(value));
    } else if (value <= 0xff) {
        output.push_back(0xcc);
        AppendBig(output, value, 1);
    } else if (value <= 0xffff) {
        output.push_back(0xcd);
        AppendBig(output, value, 2);
    } else if (value <= 0xffffffffULL) {
        output.push_back(0xce);
        AppendBig(output, value, 4);
    } else {
        output.push_back(0xcf);
        AppendBig(output, value, 8);
    }
}

/**
 * @brief Writes a raw string or byte-array field.
 * @param output Append destination.
 * @param value Arbitrary bytes copied into the output.
 */
void WriteBytes(Bytes& output, std::span<const std::uint8_t> value) {
    if (value.size() <= 31) {
        output.push_back(static_cast<std::uint8_t>(0xa0 | value.size()));
    } else if (value.size() <= 0xffff) {
        output.push_back(0xda);
        AppendBig(output, value.size(), 2);
    } else {
        output.push_back(0xdb);
        AppendBig(output, value.size(), 4);
    }
    output.insert(output.end(), value.begin(), value.end());
}

/**
 * @brief Writes a key or textual value with raw MessagePack encoding.
 * @param output Append destination.
 * @param value Text to write.
 */
void WriteText(Bytes& output, std::string_view value) {
    WriteBytes(output, {reinterpret_cast<const std::uint8_t*>(value.data()), value.size()});
}

/**
 * @brief Converts byte data to a text view.
 * @param bytes Borrowed data.
 * @return Text view of the same bytes.
 */
std::string_view AsText(std::span<const std::uint8_t> bytes) noexcept {
    if (bytes.empty()) {
        return {};
    }
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

}
