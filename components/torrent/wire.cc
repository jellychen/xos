/**
 * @file wire.cc
 * @brief Serializes handshakes, framed messages, and batched block requests.
 */

#include "wire.h"

#include <algorithm>
#include <cstring>
#include <stdexcept>
#include <utility>

namespace XOS::Torrent::Detail {

namespace {

/**
 * @brief Protocol identifier in the fixed-size handshake.
 */
constexpr std::string_view kProtocol = "BitTorrent protocol";

}

/**
 * @brief Decodes four unsigned network-order bytes.
 */
std::uint32_t LoadU32(const char* data) noexcept {
    return (std::uint32_t{static_cast<unsigned char>(data[0])} << 24) |
           (std::uint32_t{static_cast<unsigned char>(data[1])} << 16) |
           (std::uint32_t{static_cast<unsigned char>(data[2])} << 8) |
           std::uint32_t{static_cast<unsigned char>(data[3])};
}

/**
 * @brief Stores four unsigned network-order bytes.
 */
void StoreU32(char* data, std::uint32_t value) noexcept {
    for (unsigned index = 0; index < 4; ++index) {
        data[index] = static_cast<char>(value >> (24 - 8 * index));
    }
}

/**
 * @brief Stores eight unsigned network-order bytes.
 */
void StoreU64(char* data, std::uint64_t value) noexcept {
    StoreU32(data, static_cast<std::uint32_t>(value >> 32));
    StoreU32(data + 4, static_cast<std::uint32_t>(value));
}

/**
 * @brief Reads a fixed-size handshake and extracts its swarm and extension flags.
 */
Handshake ReceiveHandshake(const Socket& socket, StopSignal stop) {
    std::array<char, 68> bytes;
    socket.Read(bytes, stop);
    if (bytes[0] != 19 || std::string_view(bytes.data() + 1, 19) != kProtocol) {
        throw std::runtime_error("Invalid BitTorrent handshake");
    }
    Handshake result;
    std::copy_n(bytes.data() + 28, 20, result.hash_.data());
    std::copy_n(bytes.data() + 48, 20, result.peer_.data());
    result.extensions_ = (bytes[25] & 0x10) != 0;
    return result;
}

/**
 * @brief Writes a standard handshake with the extension bit set.
 */
void SendHandshake(const Socket& socket, StopSignal stop, const Digest& hash, const Digest& peer) {
    std::array<char, 68> bytes{};
    bytes[0] = 19;
    std::copy(kProtocol.begin(), kProtocol.end(), bytes.begin() + 1);
    bytes[25] = 0x10;
    std::copy(hash.begin(), hash.end(), bytes.begin() + 28);
    std::copy(peer.begin(), peer.end(), bytes.begin() + 48);
    socket.Write(bytes, stop);
}

/**
 * @brief Binds framing buffers to an owned socket.
 */
Wire::Wire(Socket&& socket, StopSignal stop)
    : socket_(std::move(socket)), stop_(stop), incoming_(64 * 1024) {
}

/**
 * @brief Reads ahead when the buffer has too few bytes for a prefix or complete frame.
 * @param required Number of needed unread bytes.
 * @param deadline Shared frame timeout, including partial reads.
 * @throws std::exception The peer closed the socket or the frame deadline elapsed.
 */
void Wire::Fill(std::size_t required, std::chrono::steady_clock::time_point deadline) {
    const auto unread = read_end_ - read_begin_;
    if (unread >= required) {
        return;
    }
    if (required > incoming_.size() - read_begin_) {
        // Compact only when the current frame would overrun the buffer's available tail.
        std::memmove(incoming_.data(), incoming_.data() + read_begin_, unread);
        read_begin_ = 0;
        read_end_   = unread;
        if (required > incoming_.size()) {
            incoming_.resize(required);
        }
    }
    while (read_end_ - read_begin_ < required) {
        const auto timeout = std::chrono::ceil<std::chrono::milliseconds>(
            deadline - std::chrono::steady_clock::now());
        const auto count = socket_.ReadSome(
            std::span(incoming_).subspan(read_end_),
            stop_,
            std::min(timeout, std::chrono::milliseconds(15000)));
        if (count == 0) {
            throw std::runtime_error("Peer closed the torrent connection");
        }
        read_end_ += count;
    }
}

/**
 * @brief Returns one bounded frame directly from the read-ahead buffer.
 * @return Message body borrowed until the next Read call.
 */
std::string_view Wire::Read() {
    Fill(4, std::chrono::steady_clock::now() + std::chrono::seconds(15));
    const auto size = LoadU32(incoming_.data() + read_begin_);
    if (size > 1024 * 1024) {
        throw std::runtime_error("Peer message exceeds the supported frame size");
    }
    read_begin_ += 4;
    // Allow slow frames that keep making progress, with separate bounds for idle time and total
    // time.
    const auto bodyTimeout = std::chrono::seconds(15 + std::min<std::uint32_t>(size / 512, 45));
    Fill(size, std::chrono::steady_clock::now() + bodyTimeout);
    const std::string_view frame(incoming_.data() + read_begin_, size);
    read_begin_ += size;
    return frame;
}

/**
 * @brief Serializes a complete message into one socket write.
 */
void Wire::Send(char id, std::string_view payload) {
    outgoing_.resize(5 + payload.size());
    StoreU32(outgoing_.data(), static_cast<std::uint32_t>(1 + payload.size()));
    outgoing_[4] = id;
    if (!payload.empty()) {
        std::memcpy(outgoing_.data() + 5, payload.data(), payload.size());
    }
    socket_.Write(outgoing_, stop_);
}

/**
 * @brief Advertises the local extension identifier for ut_metadata.
 */
void Wire::AdvertiseMetadata(std::size_t size) {
    std::string payload(1, '\0');
    payload += "d1:md11:ut_metadatai1ee";
    if (size != 0) {
        payload += "13:metadata_sizei" + std::to_string(size) + 'e';
    }
    payload += "4:reqqi" + std::to_string(kMaxBlockRequests) + "ee";
    Send(20, payload);
}

/**
 * @brief Bundles requests into one socket write even when they refer to different pieces.
 * @param requests Contiguous batch of wire coordinates.
 */
void Wire::Request(std::span<const BlockRequest> requests) {
    outgoing_.resize(requests.size() * 17);
    auto* frame = outgoing_.data();
    for (const auto& request : requests) {
        StoreU32(frame, 13);
        frame[4] = 6;
        StoreU32(frame + 5, request.piece_);
        StoreU32(frame + 9, request.offset_);
        StoreU32(frame + 13, request.length_);
        frame += 17;
    }
    socket_.Write(outgoing_, stop_);
}

}
