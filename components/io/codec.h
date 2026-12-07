/**
 * @file codec.h
 * @brief Converts between Unicode code points and portable file encodings.
 */

#ifndef NXR_IO_CODEC_H
#define NXR_IO_CODEC_H

#include "decoded-point.h"
#include "encoded-point.h"
#include "text-options.h"
#include "types.h"

#include <span>

namespace XOS::IO::Detail {

/**
 * @brief Decode the first complete sequence in the given bytes.
 * @param input Borrowed input bytes, beginning at a character boundary.
 * @param encoding Selected native codec.
 * @param errors Selected conversion error policy.
 * @param final Whether additional input can no longer arrive.
 * @return Decoded scalar and consumed byte count, or illegal_byte_sequence on a strict error.
 */
[[nodiscard]] Result<DecodedPoint> DecodePoint(
    std::span<const std::byte> input,
    Encoding                   encoding,
    ErrorPolicy                errors,
    bool                       final) noexcept;

/**
 * @brief Encode a single code point.
 * @param point Unicode code point, or a surrogate-escaped byte.
 * @param encoding Selected native codec.
 * @param errors Selected conversion error policy.
 * @return Encoded bytes or illegal_byte_sequence.
 */
[[nodiscard]] Result<EncodedPoint>
EncodePoint(char32_t point, Encoding encoding, ErrorPolicy errors) noexcept;

}  // namespace XOS::IO::Detail

#endif  // NXR_IO_CODEC_H
