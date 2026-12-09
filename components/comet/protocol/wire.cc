/**
 * @file wire.cc
 * @brief Implements Comet framing and bounded LZ4 block coding.
 */

#include "wire.h"
#include "../error.h"

#include <lz4.h>

namespace XOS::Comet::Detail {
namespace {

/**
 * @brief Set the length and command after constructing a frame's body.
 * @param frame Allocated bytes containing the header and body.
 * @param command Command written after the length.
 */
void WriteHeader(std::string& frame, Command command) {
    PutNumber(frame.data(), static_cast<std::uint32_t>(frame.size() - kHeaderSize));
    frame[kNumberSize] = static_cast<char>(command);
}

}  // namespace

/**
 * @brief Decode a network integer.
 * @param bytes Source bytes.
 * @return Decoded integer.
 */
std::uint32_t GetNumber(const char* bytes) noexcept {
    return (std::uint32_t(static_cast<unsigned char>(bytes[0])) << 24) |
           (std::uint32_t(static_cast<unsigned char>(bytes[1])) << 16) |
           (std::uint32_t(static_cast<unsigned char>(bytes[2])) << 8) |
           std::uint32_t(static_cast<unsigned char>(bytes[3]));
}

/**
 * @brief Encode a network integer.
 * @param bytes Destination.
 * @param number Value to write.
 */
void PutNumber(char* bytes, std::uint32_t number) noexcept {
    bytes[0] = static_cast<char>(number >> 24);
    bytes[1] = static_cast<char>(number >> 16);
    bytes[2] = static_cast<char>(number >> 8);
    bytes[3] = static_cast<char>(number);
}

/**
 * @brief Encode a push or control frame with optional LZ4 compression.
 * @param command Original wire command.
 * @param payload Body bytes.
 * @param compression Encoding to attempt.
 * @return Owned, immutable frame.
 */
Frame Encode(Command command, std::string_view payload, Compression compression) {
    auto frame = std::make_shared<std::string>(kHeaderSize, '\0');
    if (compression == Compression::LZ4 && payload.size() > kNumberSize) {
        // Give LZ4 only enough space to produce a strictly smaller wire body.
        const auto capacity = payload.size() - kNumberSize - 1;
        frame->resize(kHeaderSize + kNumberSize + capacity);
        const int written = LZ4_compress_default(
            payload.data(),
            frame->data() + kHeaderSize + kNumberSize,
            static_cast<int>(payload.size()),
            static_cast<int>(capacity));
        if (written > 0) {
            frame->resize(kHeaderSize + kNumberSize + static_cast<std::size_t>(written));
            PutNumber(frame->data() + kHeaderSize, static_cast<std::uint32_t>(payload.size()));
            WriteHeader(*frame, command == Command::TEXT ? Command::TEXT_LZ4 : Command::BINARY_LZ4);
            // Pending writes retain this frame. Retain the compact result, not the input-sized
            // workspace.
            return std::make_shared<const std::string>(frame->data(), frame->size());
        }
        frame->resize(kHeaderSize);
    }
    frame->append(payload);
    WriteHeader(*frame, command);
    return frame;
}

/**
 * @brief Encode the mandatory initial client command.
 * @param session Session identifier.
 * @param verification Configured verification string.
 * @param probe Mark this connection as a temporary candidate.
 * @return Owned authentication frame.
 */
Frame EncodeAuth(std::string_view session, std::string_view verification, bool probe) {
    auto frame = std::make_shared<std::string>(kHeaderSize + kNumberSize, '\0');
    PutNumber(
        frame->data() + kHeaderSize,
        static_cast<std::uint32_t>(session.size()) | (probe ? kProbeFlag : 0));
    frame->append(session);
    frame->append(verification);
    WriteHeader(*frame, Command::AUTH);
    return frame;
}

/**
 * @brief Decode into a bounded, reusable buffer.
 * @param payload Wire body of a compressed push.
 * @param limit Maximum allowed decoded bytes.
 * @param output Target buffer.
 * @return Failure for malformed, oversized or truncated data.
 */
std::error_code DecodeLz4(std::string_view payload, std::size_t limit, std::string& output) {
    if (payload.size() <= kNumberSize) {
        return MakeError(Error::PROTOCOL);
    }
    const auto decoded = GetNumber(payload.data());
    if (decoded > limit) {
        return std::make_error_code(std::errc::message_size);
    }
    if (decoded <= payload.size()) {
        return MakeError(Error::PROTOCOL);
    }
    output.resize(decoded);
    const int written = LZ4_decompress_safe(
        payload.data() + kNumberSize,
        output.data(),
        static_cast<int>(payload.size() - kNumberSize),
        static_cast<int>(decoded));
    return written == static_cast<int>(decoded) ? std::error_code{} : MakeError(Error::PROTOCOL);
}

}  // namespace XOS::Comet::Detail
