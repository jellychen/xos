/**
 * @file message-codec.cc
 * @brief Dispatches message codecs and allocates bounded decode destinations.
 */

#include "message-codec.h"

#include "error.h"

#include <functional>
#include <stdexcept>

namespace XOS::Zlib::Detail {
namespace {

/**
 * @brief Decode into the final container without copying the result.
 * @tparam Output Byte vector or string.
 * @param codec Selected message format.
 * @param input Encoded message.
 * @param limit Decoded size ceiling.
 * @return Complete decoded message.
 * @throws std::exception If validation, allocation or decoding fails.
 */
template <class Output>
Output Decode(const MessageCodec& codec, Bytes input, std::size_t limit) {
    /*
     * A length prefix is not proof that a payload exists. Validate large messages
     * before allocating, and count blocks with no length field in bounded space.
     */
    constexpr std::size_t kMaxHint = 4 * 1024 * 1024;
    auto                  size     = codec.estimate_ ? codec.estimate_(input) : std::nullopt;
    if (size) {
        CheckMessageSize(*size, limit);
    }
    if (!size || *size > kMaxHint) {
        size = codec.MeasureEnd(input, limit);
    }
    Output output;
    output.resize(*size);
    std::span destination(reinterpret_cast<std::uint8_t*>(output.data()), output.size());
    if (codec.decode_(input, &destination, *size) != *size) {
        throw Error(0, "ERR_INVALID_DATA", "decoded message length mismatch");
    }
    return output;
}

}  // namespace

/**
 * @brief Select the operations linked for a whole-message format.
 * @param format Candidate wire format.
 * @return Static operations, or null when unavailable.
 */
const MessageCodec* FindMessageCodec(Format format) noexcept {
    switch (format) {
#if defined(XOS_ZLIB_ENABLE_LZ4)
    case Format::LZ4: return &kLz4;
#endif
#if defined(XOS_ZLIB_ENABLE_LZ4_BLOCK)
    case Format::LZ4_BLOCK: return &kLz4Block;
#endif
#if defined(XOS_ZLIB_ENABLE_SNAPPY)
    case Format::SNAPPY: return &kSnappy;
#endif
#if defined(XOS_ZLIB_ENABLE_LZF)
    case Format::LZF: return &kLzf;
#endif
    default: return nullptr;
    }
}

/**
 * @brief Reject missing backends consistently with native stream constructors.
 * @param format Requested wire format.
 * @return Static message operations.
 * @throws Error If this format is unavailable.
 */
const MessageCodec& RequireMessageCodec(Format format) {
    const auto* codec = FindMessageCodec(format);
    if (!codec) {
        throw Error(0, "unsupported", "message codec is unavailable");
    }
    return *codec;
}

/**
 * @brief Enforce the decoded message limit.
 * @param size Requested output length.
 * @param limit Capacity in bytes.
 * @throws std::length_error When the limit is exceeded.
 */
void CheckMessageSize(std::size_t size, std::size_t limit) {
    if (size > limit) {
        throw std::length_error("decoded message exceeds the output limit");
    }
}

/**
 * @brief Decode into an owned byte vector.
 * @param input Complete message.
 * @param limit Maximum output bytes.
 * @return Decoded bytes.
 * @throws std::exception On invalid data, allocation failure or an exceeded limit.
 */
Buffer MessageCodec::End(Bytes input, std::size_t limit) const {
    return Decode<Buffer>(*this, input, limit);
}

/**
 * @brief Decode into an owned byte string.
 * @param input Complete message.
 * @param limit Maximum output bytes.
 * @return Decoded string.
 * @throws std::exception On invalid data, allocation failure or an exceeded limit.
 */
std::string MessageCodec::EndText(Bytes input, std::size_t limit) const {
    return Decode<std::string>(*this, input, limit);
}

/**
 * @brief Decode a block into an existing disjoint buffer.
 * @param input Complete message.
 * @param output Writable storage.
 * @return Bytes initialized by the decoder.
 * @throws std::exception On overlap, invalid input or insufficient storage.
 */
std::size_t MessageCodec::EndInto(Bytes input, std::span<std::uint8_t> output) const {
    if (!input.empty() && !output.empty() &&
        std::less{}(input.data(), output.data() + output.size()) &&
        std::less{}(output.data(), input.data() + input.size())) {
        throw std::invalid_argument("compressed input overlaps output storage");
    }
    return decode_(input, &output, output.size());
}

/**
 * @brief Validate and count a message without retaining the output.
 * @param input Complete message.
 * @param limit Maximum output bytes.
 * @return Validated output size.
 * @throws std::exception On invalid data or an exceeded limit.
 */
std::size_t MessageCodec::MeasureEnd(Bytes input, std::size_t limit) const {
    return decode_(input, nullptr, limit);
}

}  // namespace XOS::Zlib::Detail
