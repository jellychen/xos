/**
 * @file wire.h
 * @brief Protocol v1–v5 message types and framing operations.
 */

#ifndef XOS_MEMBERLIST_WIRE_H
#define XOS_MEMBERLIST_WIRE_H

#include "backend-types.h"
#include "config.h"
#include "message-pack.h"

#include <optional>

namespace XOS::Memberlist::Detail {

/**
 * @brief Identifies each memberlist payload by its on-wire byte.
 */
enum class MessageType : std::uint8_t {
    PING       = 0,    ///< Direct UDP or TCP probe.
    INDIRECT   = 1,    ///< UDP probe requested through another member.
    ACK        = 2,    ///< Successful probe response.
    SUSPECT    = 3,    ///< Suspect member announcement.
    ALIVE      = 4,    ///< Alive member advertisement.
    DEAD       = 5,    ///< Death or voluntary departure announcement.
    PUSH_PULL  = 6,    ///< Both sides of a TCP state exchange.
    COMPOUND   = 7,    ///< Multiple UDP messages in one datagram.
    USER       = 8,    ///< Application data on UDP or TCP.
    COMPRESSED = 9,    ///< LZW-wrapped message.
    ENCRYPTED  = 10,   ///< AES-GCM stream wrapper.
    NACK       = 11,   ///< Indirect probe timed out at its helper.
    CHECKSUM   = 12,   ///< CRC32-protected datagram.
    ERROR      = 13,   ///< Remote stream rejected an exchange.
    LABEL      = 244,  ///< Optional cluster label prefix.
};

/**
 * @brief Maximum bytes accepted per stream frame or application payload.
 */
inline constexpr std::size_t kMaxStreamBytes = 20 * 1024 * 1024;

/**
 * @brief Maximum decoded bytes for LZW-wrapped frames.
 */
inline constexpr std::size_t kMaxExpandedBytes = 2 * kMaxStreamBytes;

/**
 * @brief Decoded fields shared by packet and stream messages.
 */
struct WireMessage {
    /**
     * @brief Type and advertised membership data for the message.
     */
    MessageType type_;
    Node        node_;

    /**
     * @brief Original requester for UDP probes and target for an indirect request.
     */
    Address source_;
    Address target_;

    /**
     * @brief Name of the requester, witness, or author of the announcement.
     */
    std::string from_;

    /**
     * @brief Payload and sequence for application traffic and probe acknowledgements.
     */
    Bytes         bytes_;
    std::uint32_t sequence_ = 0;

    /**
     * @brief Whether the request joins a cluster or asks a helper for a NACK.
     */
    bool join_ = false;
    bool nack_ = false;

    /**
     * @brief Advertisements contained in state sync and payloads in compound UDP.
     */
    std::vector<Node>  nodes_;
    std::vector<Bytes> messages_;
};

/**
 * @brief Encodes a wire message without optional wrappers.
 * @param message Fields for the selected type.
 * @param stream True for stream-specific application framing.
 * @return Owned wire bytes.
 */
Bytes Encode(const WireMessage& message, bool stream);

/**
 * @brief Decodes a full message, including its type byte.
 * @param input Borrowed wire bytes.
 * @param stream Whether the message is on a stream.
 * @param status Output parse status.
 * @param depth Current depth of compression or compound wrappers.
 * @return Decoded message.
 */
WireMessage
Decode(std::span<const std::uint8_t> input, bool stream, ParseError& status, unsigned depth = 0);

/**
 * @brief Adds compression, CRC and labeling as required for the destination.
 * @param message Owned raw wire message.
 * @param config Cluster settings.
 * @param stream Whether the message is carried over TCP.
 * @param response Whether the stream is a reply on an already labeled connection.
 * @return Bytes ready for transport, or empty if encryption fails.
 */
Bytes Wrap(Bytes&& message, const Config& config, bool stream, bool response);

/**
 * @brief Checks framing from the transport and decodes the payload.
 * @param input Borrowed transport data.
 * @param config Cluster settings.
 * @param stream Whether the message is carried over TCP.
 * @param response Whether the stream is a reply on an already labeled connection.
 * @param status Output framing and decoding status.
 * @return Decoded message.
 */
WireMessage Unwrap(
    std::span<const std::uint8_t> input,
    const Config&                 config,
    bool                          stream,
    bool                          response,
    ParseError&                   status);

}

#endif
