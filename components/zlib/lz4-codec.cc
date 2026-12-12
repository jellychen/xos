/**
 * @file lz4-codec.cc
 * @brief Implements separate LZ4 frame and transport-delimited raw block formats.
 */

#include "message-codec.h"

#include "error.h"

#include <algorithm>
#include <limits>
#include <memory>
#include <stdexcept>

#include <lz4.h>
#if defined(XOS_ZLIB_ENABLE_LZ4)
#include <lz4frame.h>
#endif

namespace XOS::Zlib::Detail {
namespace {

/**
 * @brief Reject a malformed or incomplete LZ4 message.
 * @throws Error Always reports invalid data.
 */
[[noreturn]] void InvalidMessage() {
    throw Error(0, "ERR_INVALID_DATA", "invalid LZ4 message");
}

#if defined(XOS_ZLIB_ENABLE_LZ4_BLOCK)
/**
 * @brief Emit a block without an application-specific length prefix.
 * @param input Uncompressed message.
 * @param fast Increase the native match search stride.
 * @return Raw LZ4 block.
 * @throws std::exception If the input exceeds the block API or encoding fails.
 */
Buffer EncodeBlock(Bytes input, bool fast) {
    CheckMessageSize(input.size(), LZ4_MAX_INPUT_SIZE);
    const int   size  = static_cast<int>(input.size());
    const int   bound = LZ4_compressBound(size);
    Buffer      output(bound);
    const auto* source  = input.empty() ? "" : reinterpret_cast<const char*>(input.data());
    const int   written = LZ4_compress_fast(
        source, reinterpret_cast<char*>(output.data()), size, bound, fast ? 4 : 1);
    if (written <= 0) {
        throw Error(0, "ERR_COMPRESSION_FAILED", "LZ4 block compression failed");
    }
    output.resize(written);
    return output;
}

/**
 * @brief Read a literal or match length with its optional extension bytes.
 * @param input Remaining bytes advanced past the length extension.
 * @param length Initial token nibble.
 * @return Full length before the minimum match adjustment.
 * @throws Error If a length is truncated or exceeds the native block range.
 */
std::size_t ReadLength(Bytes& input, std::size_t length) {
    if (length == 15) {
        for (;;) {
            if (input.empty() || length > std::numeric_limits<int>::max() - 255) {
                InvalidMessage();
            }
            const auto extra = input.front();
            input            = input.subspan(1);
            length += extra;
            if (extra != 255) {
                break;
            }
        }
    }
    return length;
}

/**
 * @brief Count raw LZ4 sequences without reconstructing match data.
 * @param input Complete encoded block.
 * @param limit Maximum decoded size.
 * @return Exact block size.
 * @throws std::exception For invalid offsets, truncated tokens or excessive output.
 */
std::size_t MeasureBlock(Bytes input, std::size_t limit) {
    std::size_t size      = 0;
    std::size_t lastMatch = 0;
    while (!input.empty()) {
        const auto token    = input.front();
        input               = input.subspan(1);
        const auto literals = ReadLength(input, token >> 4);
        if (literals > input.size()) {
            InvalidMessage();
        }
        CheckMessageSize(literals, limit - size);
        size += literals;
        input = input.subspan(literals);
        if (input.empty()) {
            /*
             * A block with matches ends in at least five literals. Its last
             * match starts at least twelve bytes before the end of the output.
             */
            if (lastMatch != 0 && (literals < 5 || size - lastMatch < 12)) {
                InvalidMessage();
            }
            return size;
        }
        if (input.size() < 2) {
            InvalidMessage();
        }
        const std::size_t distance = input[0] | (input[1] << 8);
        if (distance == 0 || distance > size) {
            InvalidMessage();
        }
        input            = input.subspan(2);
        const auto count = ReadLength(input, token & 15) + 4;
        CheckMessageSize(count, limit - size);
        lastMatch = size;
        size += count;
    }
    InvalidMessage();
}

/**
 * @brief Decode straight into the transport buffer or count the block tokens.
 * @param input Complete encoded block.
 * @param output Destination or null for size measurement.
 * @param limit Maximum writable bytes.
 * @return Decoded byte count.
 * @throws std::exception If the block is invalid or the buffer is too small.
 */
std::size_t DecodeBlock(Bytes input, std::span<std::uint8_t>* output, std::size_t limit) {
    constexpr auto kMax = static_cast<std::size_t>(std::numeric_limits<int>::max());
    CheckMessageSize(input.size(), kMax);
    limit = std::min(limit, kMax);
    if (!output || limit == 0) {
        return MeasureBlock(input, limit);
    }
    if (input.empty()) {
        InvalidMessage();
    }
    const int size = LZ4_decompress_safe(
        reinterpret_cast<const char*>(input.data()),
        reinterpret_cast<char*>(output->data()),
        static_cast<int>(input.size()),
        static_cast<int>(limit));
    if (size < 0) {
        /*
         * The native error combines corrupt input and short output. Only rescan
         * on failure, so sufficient caller buffers need just one native pass.
         */
        (void)MeasureBlock(input, limit);
        InvalidMessage();
    }
    return static_cast<std::size_t>(size);
}
#endif

#if defined(XOS_ZLIB_ENABLE_LZ4)
/**
 * @brief Encode a standard LZ4 frame with a content length when nonempty.
 * @param input Message bytes.
 * @param fast Increase the match search stride.
 * @return Complete frame.
 * @throws std::exception On allocation or native compression failure.
 */
Buffer EncodeFrame(Bytes input, bool fast) {
    LZ4F_preferences_t preferences{};
    preferences.frameInfo.contentSize = input.size();
    preferences.compressionLevel      = fast ? -4 : 0;
    const auto bound                  = LZ4F_compressFrameBound(input.size(), &preferences);
    if (LZ4F_isError(bound) || bound < input.size()) {
        throw std::length_error("LZ4 frame too large");
    }
    Buffer      output(bound);
    const void* source = input.empty() ? static_cast<const void*>("") : input.data();
    const auto  size =
        LZ4F_compressFrame(output.data(), output.size(), source, input.size(), &preferences);
    if (LZ4F_isError(size)) {
        throw Error(0, "ERR_COMPRESSION_FAILED", LZ4F_getErrorName(size));
    }
    output.resize(size);
    return output;
}

/**
 * @brief Read the optional little-endian size without allocating a decoder.
 * @param input Borrowed LZ4 frame.
 * @return Unchecked content size or no hint for an absent or incomplete field.
 */
std::optional<std::size_t> EstimateFrame(Bytes input) noexcept {
    if (input.size() < 15 || input[0] != 4 || input[1] != 0x22 || input[2] != 0x4d ||
        input[3] != 0x18 || (input[4] & 0xca) != 0x48 ||
        ((input[4] & 1) != 0 && input.size() < 19)) {
        return std::nullopt;
    }
    std::uint64_t size = 0;
    for (unsigned index = 0; index < 8; ++index) {
        size |= static_cast<std::uint64_t>(input[6 + index]) << (index * 8);
    }
    if (size > std::numeric_limits<std::size_t>::max()) {
        return std::nullopt;
    }
    return static_cast<std::size_t>(size);
}

/**
 * @brief Decode one frame, including those without an advertised content size.
 * @param input Entire frame borrowed for the call.
 * @param output Writable span or null to count with bounded scratch space.
 * @param limit Maximum decoded bytes.
 * @return Verified decoded size.
 * @throws std::exception For invalid data, memory failure or insufficient storage.
 */
std::size_t DecodeFrame(Bytes input, std::span<std::uint8_t>* output, std::size_t limit) {
    if (input.empty()) {
        InvalidMessage();
    }
    LZ4F_dctx* raw = nullptr;
    if (LZ4F_isError(LZ4F_createDecompressionContext(&raw, LZ4F_VERSION))) {
        throw std::bad_alloc();
    }
    std::unique_ptr<LZ4F_dctx, decltype(&LZ4F_freeDecompressionContext)> context(
        raw, LZ4F_freeDecompressionContext);
    constexpr std::size_t kScratchSize = 64 * 1024;
    Buffer                scratch(output ? 0 : kScratchSize);
    std::size_t           size  = 0;
    std::uint8_t          probe = 0;
    for (;;) {
        const auto remaining = limit - size;
        auto       target    = output ? output->subspan(size) : std::span(scratch);
        if (remaining == 0) {
            target = {&probe, 1};
        } else if (remaining < target.size()) {
            target = target.first(remaining);
        }
        auto       consumed = input.size();
        auto       produced = target.size();
        const auto pending  = LZ4F_decompress(
            context.get(), target.data(), &produced, input.data(), &consumed, nullptr);
        if (LZ4F_isError(pending) || (pending != 0 && consumed == 0 && produced == 0)) {
            InvalidMessage();
        }
        CheckMessageSize(produced, remaining);
        size += produced;
        input = input.subspan(consumed);
        if (pending == 0) {
            if (!input.empty()) {
                InvalidMessage();
            }
            return size;
        }
    }
}
#endif

}  // namespace

#if defined(XOS_ZLIB_ENABLE_LZ4)
/**
 * @brief Standard frame operations.
 */
const MessageCodec kLz4{EncodeFrame, DecodeFrame, EstimateFrame};
#endif

#if defined(XOS_ZLIB_ENABLE_LZ4_BLOCK)
/**
 * @brief Transport-delimited raw blocks have no size prefix.
 */
const MessageCodec kLz4Block{EncodeBlock, DecodeBlock, nullptr};
#endif

}  // namespace XOS::Zlib::Detail
