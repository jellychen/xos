/**
 * @file snappy-codec.cc
 * @brief Compresses raw Snappy messages using the portable Snappy C API.
 */

#include "message-codec.h"

#include "error.h"

#include <limits>
#include <stdexcept>

#include <snappy-c.h>

namespace XOS::Zlib::Detail {
namespace {

/**
 * @brief Read the varint length of an unframed Snappy message.
 * @param input Encoded bytes borrowed for the call.
 * @return Advertised length or no value for an invalid prefix.
 */
std::optional<std::size_t> Estimate(Bytes input) noexcept {
    std::size_t size = 0;
    if (input.empty() ||
        snappy_uncompressed_length(
            reinterpret_cast<const char*>(input.data()), input.size(), &size) != SNAPPY_OK) {
        return std::nullopt;
    }
    return size;
}

/**
 * @brief Encode a message with the standard fast Snappy block compressor.
 * @param input Contiguous input bytes.
 * @param fast Snappy's default encoder already favors speed.
 * @return A Snappy block containing the decoded length.
 * @throws std::exception If the message is too large or the encoder fails.
 */
Buffer Encode(Bytes input, [[maybe_unused]] bool fast) {
    /*
     * The format uses a 32-bit length. Leave space for the native worst-case
     * expansion before evaluating the bound on 32-bit platforms.
     */
    if (input.size() > std::numeric_limits<std::uint32_t>::max() ||
        input.size() > std::numeric_limits<std::size_t>::max() - input.size() / 6 - 32) {
        throw std::length_error("Snappy input too large");
    }
    auto        capacity = snappy_max_compressed_length(input.size());
    Buffer      output(capacity);
    const auto* source = input.empty() ? "" : reinterpret_cast<const char*>(input.data());
    if (snappy_compress(source, input.size(), reinterpret_cast<char*>(output.data()), &capacity) !=
        SNAPPY_OK) {
        throw Error(0, "ERR_COMPRESSION_FAILED", "Snappy compression failed");
    }
    output.resize(capacity);
    return output;
}

/**
 * @brief Decode to caller storage or validate the complete Snappy block.
 * @param input Encoded message.
 * @param output Writable destination or null to count only.
 * @param limit Maximum decoded length.
 * @return Decoded bytes.
 * @throws std::exception For invalid input or an exceeded limit.
 */
std::size_t Decode(Bytes input, std::span<std::uint8_t>* output, std::size_t limit) {
    const auto size = Estimate(input);
    if (!size) {
        throw Error(0, "ERR_INVALID_DATA", "invalid Snappy length");
    }
    CheckMessageSize(*size, limit);
    const auto* source = reinterpret_cast<const char*>(input.data());
    if (output && *size != 0) {
        auto length = *size;
        if (snappy_uncompress(
                source, input.size(), reinterpret_cast<char*>(output->data()), &length) !=
                SNAPPY_OK ||
            length != *size) {
            throw Error(0, "ERR_INVALID_DATA", "invalid Snappy data");
        }
    } else if (snappy_validate_compressed_buffer(source, input.size()) != SNAPPY_OK) {
        throw Error(0, "ERR_INVALID_DATA", "invalid Snappy data");
    }
    return *size;
}

}  // namespace

/**
 * @brief Raw Snappy operations with a constant-space length query.
 */
const MessageCodec kSnappy{Encode, Decode, Estimate};

}  // namespace XOS::Zlib::Detail
