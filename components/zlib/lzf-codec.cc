/**
 * @file lzf-codec.cc
 * @brief Encodes and decodes raw LZF blocks with an 8 KiB history window.
 */

#include "message-codec.h"

#include "error.h"

#include <algorithm>
#include <array>
#include <cstring>

namespace XOS::Zlib::Detail {
namespace {

/**
 * @brief End a malformed LZF block without reading outside the supplied message.
 * @throws Error Always reports invalid input.
 */
[[noreturn]] void InvalidBlock() {
    throw Error(0, "ERR_INVALID_DATA", "invalid LZF block");
}

/**
 * @brief Append runs of at most 32 literal bytes.
 * @param output Encoded block being built.
 * @param bytes Borrowed literal bytes.
 * @throws std::bad_alloc If the output cannot grow.
 */
void AppendLiterals(Buffer& output, Bytes bytes) {
    while (!bytes.empty()) {
        const auto count = std::min<std::size_t>(32, bytes.size());
        output.push_back(static_cast<std::uint8_t>(count - 1));
        output.insert(output.end(), bytes.data(), bytes.data() + count);
        bytes = bytes.subspan(count);
    }
}

/**
 * @brief Match three-byte prefixes and emit literal or backward-reference tokens.
 * @param input Complete message borrowed during encoding.
 * @param fast Use the same single-candidate search for both speed settings.
 * @return A raw LZF block. The empty message is represented by an empty block.
 * @throws std::exception If the output cannot be allocated.
 */
Buffer Encode(Bytes input, [[maybe_unused]] bool fast) {
    Buffer output;
    output.reserve(input.size() + input.size() / 32 + 1);
    std::array<std::uint16_t, 4096> positions{};
    std::size_t                     position = 0;
    std::size_t                     literals = 0;
    while (input.size() - position >= 3) {
        /*
         * The low 16 bits suffice for the 13-bit distance. Compare the bytes even
         * after wrapping, so a stale hash entry can never create a false match.
         */
        const auto*         source   = input.data() + position;
        const std::uint32_t key      = (source[0] << 16) | (source[1] << 8) | source[2];
        auto&               previous = positions[(key * 2654435761U) >> 20];
        const auto          distance = static_cast<std::uint16_t>(position - previous);
        previous                     = static_cast<std::uint16_t>(position);
        if (distance == 0 || distance > 8192 || distance > position ||
            std::memcmp(source, source - distance, 3) != 0) {
            ++position;
            continue;
        }

        const auto  maximum = std::min<std::size_t>(264, input.size() - position);
        std::size_t count   = 3;
        const auto* match   = source - distance;
        while (count < maximum && source[count] == match[count]) {
            ++count;
        }
        AppendLiterals(output, input.subspan(literals, position - literals));
        const auto offset = distance - 1;
        const auto length = std::min<std::size_t>(count - 2, 7);
        output.push_back(static_cast<std::uint8_t>((length << 5) | (offset >> 8)));
        if (length == 7) {
            output.push_back(static_cast<std::uint8_t>(count - 9));
        }
        output.push_back(static_cast<std::uint8_t>(offset));
        position += count;
        literals = position;
    }
    AppendLiterals(output, input.subspan(literals));
    return output;
}

/**
 * @brief Expand an LZF block or validate its token lengths without an output allocation.
 * @param input Complete encoded message.
 * @param output Caller storage or null when measuring.
 * @param limit Maximum decoded bytes.
 * @return Decoded byte count.
 * @throws std::exception On truncation, invalid distance or excessive output.
 */
std::size_t Decode(Bytes input, std::span<std::uint8_t>* output, std::size_t limit) {
    std::size_t size = 0;
    while (!input.empty()) {
        const auto control = input.front();
        input              = input.subspan(1);
        if (control < 32) {
            const std::size_t count = control + 1;
            if (input.size() < count) {
                InvalidBlock();
            }
            CheckMessageSize(count, limit - size);
            if (output) {
                std::memcpy(output->data() + size, input.data(), count);
            }
            input = input.subspan(count);
            size += count;
            continue;
        }

        std::size_t count = (control >> 5) + 2;
        if (count == 9) {
            if (input.empty()) {
                InvalidBlock();
            }
            count += input.front();
            input = input.subspan(1);
        }
        if (input.empty()) {
            InvalidBlock();
        }
        const std::size_t distance = ((control & 31) << 8) + input.front() + 1;
        if (distance > size) {
            InvalidBlock();
        }
        input = input.subspan(1);
        CheckMessageSize(count, limit - size);
        if (output) {
            /*
             * Each copy uses initialized history. Doubling it handles overlapping
             * references without reading bytes that have not been produced yet.
             */
            auto*       target = output->data() + size;
            const auto* source = target - distance;
            std::size_t copied = 0;
            while (copied < count) {
                const auto length = std::min(distance + copied, count - copied);
                std::memcpy(target + copied, source, length);
                copied += length;
            }
        }
        size += count;
    }
    return size;
}

}  // namespace

/**
 * @brief LZF blocks have no length metadata.
 */
const MessageCodec kLzf{Encode, Decode, nullptr};

}  // namespace XOS::Zlib::Detail
