/**
 * @file codec.cc
 * @brief Implements UTF-8, UTF-16, UTF-32, ASCII, and Latin-1 conversion.
 */

#include "codec.h"

namespace XOS::IO::Detail {

namespace {

/**
 * @brief Extract an unsigned byte without sign extension.
 * @param byte Byte from the encoded stream.
 * @return Unsigned value in the range 0 through 255.
 */
unsigned Value(std::byte byte) noexcept {
    return std::to_integer<unsigned>(byte);
}

/**
 * @brief Read a two- or four-byte code unit in the requested byte order.
 * @param bytes Borrowed code-unit bytes.
 * @param littleEndian Whether the first byte is least significant.
 * @return Unsigned code unit.
 */
char32_t ReadUnit(std::span<const std::byte> bytes, bool littleEndian) noexcept {
    char32_t value = 0;
    for (std::size_t index = 0; index < bytes.size(); ++index) {
        const auto source = littleEndian ? bytes.size() - 1 - index : index;
        value             = (value << 8) | Value(bytes[source]);
    }
    return value;
}

/**
 * @brief Append one code unit to inline encoder output.
 * @param result Encoder output with capacity for the given unit.
 * @param unit Unit value.
 * @param width Unit size in bytes.
 * @param littleEndian Whether the least significant byte comes first.
 */
void AppendUnit(
    EncodedPoint& result,
    char32_t      unit,
    std::size_t   width,
    bool          littleEndian) noexcept {
    for (std::size_t index = 0; index < width; ++index) {
        const auto shift               = 8 * (littleEndian ? index : width - 1 - index);
        result.bytes_[result.count_++] = static_cast<std::byte>((unit >> shift) & 0xff);
    }
}

/**
 * @brief Handle a malformed sequence using the caller's decoding policy.
 * @param input Borrowed malformed bytes.
 * @param count Number of bytes in the malformed prefix.
 * @param errors Conversion error policy.
 * @param escape Whether the codec supports surrogate escape.
 * @return Replacement, ignored bytes, escape value, or an error.
 */
Result<DecodedPoint> DecodeError(
    std::span<const std::byte> input,
    std::size_t                count,
    ErrorPolicy                errors,
    bool                       escape) noexcept {
    switch (errors) {
    case ErrorPolicy::IGNORE:  return Result<DecodedPoint>::Success({{}, count});
    case ErrorPolicy::REPLACE: return Result<DecodedPoint>::Success({U'\ufffd', count});
    case ErrorPolicy::SURROGATE_ESCAPE:
        if (escape && Value(input.front()) >= 128) {
            return Result<DecodedPoint>::Success(
                {static_cast<char32_t>(0xdc00 + Value(input.front())), 1});
        }
        break;
    case ErrorPolicy::STRICT: break;
    }
    return Result<DecodedPoint>::Failure(std::make_error_code(std::errc::illegal_byte_sequence));
}

/**
 * @brief Decode a UTF-8 prefix and identify its complete malformed or valid sequence.
 * @param input Borrowed nonempty byte span.
 * @param errors Conversion error policy.
 * @param final Whether the input cannot grow.
 * @return Decoded scalar, incomplete marker, or error.
 */
Result<DecodedPoint>
DecodeUtf8(std::span<const std::byte> input, ErrorPolicy errors, bool final) noexcept {
    const auto first = Value(input.front());
    if (first < 0x80) {
        return Result<DecodedPoint>::Success({static_cast<char32_t>(first), 1});
    }
    if (first < 0xc2 || first > 0xf4) {
        return DecodeError(input, 1, errors, true);
    }
    const std::size_t width = first < 0xe0 ? 2 : first < 0xf0 ? 3 : 4;
    char32_t          point = first & (0x7fU >> width);
    for (std::size_t index = 1; index < width; ++index) {
        if (index == input.size()) {
            return final ? DecodeError(input, index, errors, true)
                         : Result<DecodedPoint>::Success({});
        }
        const auto next = Value(input[index]);
        // The restricted second byte excludes overlong sequences, surrogates, and out-of-range
        // scalars.
        const bool restricted =
            index == 1 && ((first == 0xe0 && next < 0xa0) || (first == 0xed && next >= 0xa0) ||
                           (first == 0xf0 && next < 0x90) || (first == 0xf4 && next >= 0x90));
        if ((next & 0xc0U) != 0x80U || restricted) {
            return DecodeError(input, index, errors, true);
        }
        point = (point << 6) | (next & 0x3fU);
    }
    return Result<DecodedPoint>::Success({point, width});
}

/**
 * @brief Decode a UTF-16 or UTF-32 prefix, including surrogate pairs.
 * @param input Borrowed nonempty byte span.
 * @param encoding Selected UTF-16 or UTF-32 encoding.
 * @param errors Conversion error policy.
 * @param final Whether the input cannot grow.
 * @return Decoded scalar, incomplete marker, or error.
 */
Result<DecodedPoint> DecodeWide(
    std::span<const std::byte> input,
    Encoding                   encoding,
    ErrorPolicy                errors,
    bool                       final) noexcept {
    const bool        wide   = encoding == Encoding::UTF32_LE || encoding == Encoding::UTF32_BE;
    const bool        little = encoding == Encoding::UTF16_LE || encoding == Encoding::UTF32_LE;
    const std::size_t width  = wide ? 4 : 2;
    if (input.size() < width) {
        return final ? DecodeError(input, input.size(), errors, false)
                     : Result<DecodedPoint>::Success({});
    }
    const auto first = ReadUnit(input.first(width), little);
    if (!wide && first >= 0xd800 && first <= 0xdbff) {
        if (input.size() < 4) {
            return final ? DecodeError(input, input.size(), errors, false)
                         : Result<DecodedPoint>::Success({});
        }
        const auto second = ReadUnit(input.subspan(2, 2), little);
        if (second < 0xdc00 || second > 0xdfff) {
            return DecodeError(input, 2, errors, false);
        }
        return Result<DecodedPoint>::Success(
            {static_cast<char32_t>(0x10000 + ((first - 0xd800) << 10) + (second - 0xdc00)), 4});
    }
    if (first > 0x10ffff || (first >= 0xd800 && first <= 0xdfff)) {
        return DecodeError(input, width, errors, false);
    }
    return Result<DecodedPoint>::Success({first, width});
}

}  // namespace

/**
 * @brief Select the decoder for one character.
 * @param input Borrowed starting bytes.
 * @param encoding Selected codec.
 * @param errors Conversion error policy.
 * @param final Whether further bytes may arrive.
 * @return Decoded scalar, number consumed, or error.
 */
Result<DecodedPoint> DecodePoint(
    std::span<const std::byte> input,
    Encoding                   encoding,
    ErrorPolicy                errors,
    bool                       final) noexcept {
    if (input.empty()) {
        return Result<DecodedPoint>::Success({});
    }
    switch (encoding) {
    case Encoding::UTF8: return DecodeUtf8(input, errors, final);
    case Encoding::ASCII:
        if (Value(input.front()) >= 128) {
            return DecodeError(input, 1, errors, true);
        }
        [[fallthrough]];
    case Encoding::LATIN1:
        return Result<DecodedPoint>::Success({static_cast<char32_t>(Value(input.front())), 1});
    case Encoding::UTF16_LE:
    case Encoding::UTF16_BE:
    case Encoding::UTF32_LE:
    case Encoding::UTF32_BE: return DecodeWide(input, encoding, errors, final);
    case Encoding::UTF8_SIG:
    case Encoding::UTF16:
    case Encoding::UTF32:
        // Signatures are resolved before calling this byte-order-specific decoder.
        break;
    }
    return Result<DecodedPoint>::Failure(std::make_error_code(std::errc::invalid_argument));
}

/**
 * @brief Convert a scalar to bytes, handling unsupported values before emission.
 * @param point Unicode scalar or escaped byte.
 * @param encoding Selected codec.
 * @param errors Conversion error policy.
 * @return Encoded bytes or an error.
 */
Result<EncodedPoint> EncodePoint(char32_t point, Encoding encoding, ErrorPolicy errors) noexcept {
    EncodedPoint result;
    const bool   escaped = encoding == Encoding::UTF8 || encoding == Encoding::ASCII;
    if (errors == ErrorPolicy::SURROGATE_ESCAPE && escaped && point >= 0xdc80 && point <= 0xdcff) {
        AppendUnit(result, point - 0xdc00, 1, true);
        return Result<EncodedPoint>::Success(result);
    }
    const auto ceiling = encoding == Encoding::ASCII    ? 0x7fU
                         : encoding == Encoding::LATIN1 ? 0xffU
                                                        : 0x10ffffU;
    if (point > ceiling || (point >= 0xd800 && point <= 0xdfff)) {
        if (errors == ErrorPolicy::IGNORE) {
            return Result<EncodedPoint>::Success(result);
        }
        if (errors != ErrorPolicy::REPLACE) {
            return Result<EncodedPoint>::Failure(
                std::make_error_code(std::errc::illegal_byte_sequence));
        }
        point = U'?';
    }
    switch (encoding) {
    case Encoding::ASCII:
    case Encoding::LATIN1: AppendUnit(result, point, 1, true); break;
    case Encoding::UTF8:
        if (point <= 0x7f) {
            AppendUnit(result, point, 1, true);
        } else {
            const std::size_t width = point <= 0x7ff ? 2 : point <= 0xffff ? 3 : 4;
            const auto        lead  = (0xffU << (8 - width)) & 0xffU;
            AppendUnit(result, lead | (point >> (6 * (width - 1))), 1, true);
            for (auto remaining = width - 1; remaining > 0; --remaining) {
                AppendUnit(result, 0x80U | ((point >> (6 * (remaining - 1))) & 0x3fU), 1, true);
            }
        }
        break;
    case Encoding::UTF16_LE:
    case Encoding::UTF16_BE:
        if (point >= 0x10000) {
            point -= 0x10000;
            AppendUnit(result, 0xd800 | (point >> 10), 2, encoding == Encoding::UTF16_LE);
            point = 0xdc00 | (point & 0x3ff);
        }
        AppendUnit(result, point, 2, encoding == Encoding::UTF16_LE);
        break;
    case Encoding::UTF32_LE:
    case Encoding::UTF32_BE: AppendUnit(result, point, 4, encoding == Encoding::UTF32_LE); break;
    default:
        return Result<EncodedPoint>::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    return Result<EncodedPoint>::Success(result);
}

}  // namespace XOS::IO::Detail
