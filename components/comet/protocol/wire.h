/**
 * @file wire.h
 * @brief Defines commands and portable frame encoding shared by TCP and KCP.
 */

#ifndef XOS_COMET_PROTOCOL_WIRE_H
#define XOS_COMET_PROTOCOL_WIRE_H

#include "../server/push-result.h"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

namespace XOS::Comet::Detail {

/**
 * @brief Frame command encoded in a single byte.
 */
enum class Command : std::uint8_t {
    /**
     * @brief First client frame carrying the session and verification string.
     */
    AUTH = 1,
    /**
     * @brief Server accepted authentication.
     */
    AUTH_OK = 2,
    /**
     * @brief Server did not accept authentication.
     */
    AUTH_FAILED = 3,
    /**
     * @brief Server heartbeat challenge.
     */
    PING = 4,
    /**
     * @brief Client's matching heartbeat response.
     */
    PONG = 5,
    /**
     * @brief Uncompressed string or arbitrary binary data.
     */
    TEXT   = 6,
    BINARY = 7,
    /**
     * @brief LZ4 block with decoded size followed by compressed bytes.
     */
    TEXT_LZ4   = 8,
    BINARY_LZ4 = 9,
    /**
     * @brief Round-trip measurement, echoed by the server with the same token.
     */
    HELLO = 10,
    /**
     * @brief The server accepted a temporary candidate's credentials.
     */
    PROBE_OK = 11,
    /**
     * @brief Make this verified candidate the active online connection.
     */
    ACTIVATE = 12,
    /**
     * @brief Best-effort notification that a verified stream is closing.
     */
    CLOSE = 13,
};

/**
 * @brief A shared immutable encoded frame, retained by asynchronous writes.
 */
using Frame = std::shared_ptr<const std::string>;
/**
 * @brief Four big-endian length bytes followed by the command.
 */
inline constexpr std::size_t kHeaderSize = 5;
/**
 * @brief Bound application allocations and codec input lengths.
 */
inline constexpr std::size_t kMaxAuthBytes = 8192;
/**
 * @brief Upper bound for an application frame.
 */
inline constexpr std::size_t kMaxPacketBytes = 64 * 1024 * 1024;
/**
 * @brief Minimum body limit for lengths and heartbeat tokens.
 */
inline constexpr std::size_t kNumberSize = 4;
/**
 * @brief Authentication flag in the high bit of the session length.
 */
inline constexpr std::uint32_t kProbeFlag = 0x80000000u;
/**
 * @brief CLOSE body identifying the replacement of an existing online session.
 */
inline constexpr char kCloseReplaced = 1;

/**
 * @brief Decode a four-byte big-endian value.
 * @param bytes At least four readable bytes.
 * @return Decoded integer.
 */
std::uint32_t GetNumber(const char* bytes) noexcept;

/**
 * @brief Encode a four-byte big-endian value.
 * @param bytes At least four writable bytes.
 * @param number Integer in host byte order.
 */
void PutNumber(char* bytes, std::uint32_t number) noexcept;

/**
 * @brief Encode an owned wire frame.
 * @param command Frame command.
 * @param payload Borrowed body.
 * @param compression Select optional compression for TEXT and BINARY.
 * @return Immutable encoded frame.
 */
Frame Encode(
    Command          command,
    std::string_view payload,
    Compression      compression = Compression::NONE);

/**
 * @brief Encode an authentication frame.
 * @param session Session ID.
 * @param verification Verification string.
 * @param probe True when authentication must defer online registration.
 * @return Immutable wire frame.
 */
Frame EncodeAuth(std::string_view session, std::string_view verification, bool probe);

/**
 * @brief Expand a compressed frame after validating its advertised decoded size.
 * @param payload Four decoded-length bytes followed by a complete LZ4 block.
 * @param limit Maximum decoded size in bytes.
 * @param output Reused decompression buffer.
 * @return Message-size or protocol error, or success.
 */
std::error_code DecodeLz4(std::string_view payload, std::size_t limit, std::string& output);

}  // namespace XOS::Comet::Detail

#endif
