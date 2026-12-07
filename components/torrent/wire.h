/**
 * @file wire.h
 * @brief Implements BitTorrent peer message framing and handshakes.
 */

#ifndef XOS_TORRENT_WIRE_H
#define XOS_TORRENT_WIRE_H

#include "block-request.h"
#include "digest.h"
#include "socket.h"

#include <chrono>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace XOS::Torrent::Detail {

/**
 * @brief Mandatory BitTorrent handshake data.
 */
struct Handshake {
    /**
     * @brief Swarm id on the wire.
     */
    Digest hash_;
    /**
     * @brief Remote peer id.
     */
    Digest peer_;
    /**
     * @brief Whether the other side understands BEP 10 messages.
     */
    bool extensions_;
};

/**
 * @brief Decodes an unsigned four-byte network-order field.
 */
[[nodiscard]] std::uint32_t LoadU32(const char* data) noexcept;

/**
 * @brief Stores an unsigned four-byte network-order field.
 */
void StoreU32(char* data, std::uint32_t value) noexcept;

/**
 * @brief Stores an unsigned eight-byte network-order field.
 */
void StoreU64(char* data, std::uint64_t value) noexcept;

/**
 * @brief Reads a standard BitTorrent handshake.
 */
[[nodiscard]] Handshake ReceiveHandshake(const Socket& socket, StopSignal stop);

/**
 * @brief Sends a handshake advertising BEP 10.
 */
void SendHandshake(const Socket& socket, StopSignal stop, const Digest& hash, const Digest& peer);

/**
 * @brief Framed messages on an owned connection with reusable receive and send buffers.
 */
class Wire {
public:

    /**
     * @brief Takes ownership of a handshaken socket and borrows its cancellation flag.
     */
    Wire(Socket&& socket, StopSignal stop);

    /**
     * @brief Reads the next message body, excluding its length field.
     */
    [[nodiscard]] std::string_view Read();

    /**
     * @brief Sends a message id and optional payload.
     */
    void Send(char id, std::string_view payload = {});

    /**
     * @brief Sends BEP 10 extension negotiation, including metadata size when serving.
     */
    void AdvertiseMetadata(std::size_t size);

    /**
     * @brief Sends one batch of requests across one or more pieces.
     * @param requests Wire coordinates of each outstanding block.
     */
    void Request(std::span<const BlockRequest> requests);

private:

    /**
     * @brief Ensures the unread buffer contains the requested number of bytes.
     * @param required Number of contiguous bytes needed.
     * @param deadline Timeout shared by the entire frame.
     */
    void Fill(std::size_t required, std::chrono::steady_clock::time_point deadline);

    /**
     * @brief Connected socket for this peer.
     */
    Socket socket_;
    /**
     * @brief Stops the current operation when its owner is canceled.
     */
    StopSignal stop_;
    /**
     * @brief Read-ahead buffer shared by consecutive inbound frames.
     */
    std::vector<char> incoming_;
    /**
     * @brief Half-open range of unread bytes in incoming_.
     */
    std::size_t read_begin_ = 0;
    std::size_t read_end_   = 0;
    /**
     * @brief Reused storage for bundled outbound writes.
     */
    std::string outgoing_;
};

}

#endif
