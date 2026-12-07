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

/** @brief Protocol identifier in the fixed-size handshake. */
constexpr std::string_view kProtocol = "BitTorrent protocol";

}

/** @brief Decodes four unsigned network-order bytes. */
std::uint32_t LoadU32(const char* data) noexcept {
    return (std::uint32_t{static_cast<unsigned char>(data[0])} << 24) |
           (std::uint32_t{static_cast<unsigned char>(data[1])} << 16) |
           (std::uint32_t{static_cast<unsigned char>(data[2])} << 8) |
           std::uint32_t{static_cast<unsigned char>(data[3])};
}

/** @brief Stores four unsigned network-order bytes. */
void StoreU32(char* data, std::uint32_t value) noexcept {
    for (unsigned index = 0; index < 4; ++index) {
        data[index] = static_cast<char>(value >> (24 - 8 * index));
    }
}

/** @brief Stores eight unsigned network-order bytes. */
void StoreU64(char* data, std::uint64_t value) noexcept {
    StoreU32(data, static_cast<std::uint32_t>(value >> 32));
    StoreU32(data + 4, static_cast<std::uint32_t>(value));
}

/** @brief Reads a fixed-size handshake and extracts its swarm and extension flags. */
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

/** @brief Writes a standard handshake with the extension bit set. */
void SendHandshake(const Socket& socket, StopSignal stop, const Digest& hash, const Digest& peer) {
    std::array<char, 68> bytes{};
    bytes[0] = 19;
    std::copy(kProtocol.begin(), kProtocol.end(), bytes.begin() + 1);
    bytes[25] = 0x10;
    std::copy(hash.begin(), hash.end(), bytes.begin() + 28);
    std::copy(peer.begin(), peer.end(), bytes.begin() + 48);
    socket.Write(bytes, stop);
}

/** @brief Binds framing buffers to an owned socket. */
Wire::Wire(Socket&& socket, StopSignal stop) : socket_(std::move(socket)), stop_(stop) {
}

/** @brief Reads one bounded frame and reuses its storage for the next message. */
std::string_view Wire::Read() {
    std::array<char, 4> prefix;
    socket_.Read(prefix, stop_);
    const auto size = LoadU32(prefix.data());
    if (size > 1024 * 1024) {
        throw std::runtime_error("Peer message exceeds the supported frame size");
    }
    incoming_.resize(size);
    socket_.Read(incoming_, stop_);
    return incoming_;
}

/** @brief Serializes a complete message into one socket write. */
void Wire::Send(char id, std::string_view payload) {
    outgoing_.resize(5 + payload.size());
    StoreU32(outgoing_.data(), static_cast<std::uint32_t>(1 + payload.size()));
    outgoing_[4] = id;
    if (!payload.empty()) {
        std::memcpy(outgoing_.data() + 5, payload.data(), payload.size());
    }
    socket_.Write(outgoing_, stop_);
}

/** @brief Advertises the local extension identifier for ut_metadata. */
void Wire::AdvertiseMetadata(std::size_t size) {
    std::string payload(1, '\0');
    payload += "d1:md11:ut_metadatai1ee";
    if (size != 0) {
        payload += "13:metadata_sizei" + std::to_string(size) + 'e';
    }
    payload += 'e';
    Send(20, payload);
}

/** @brief Sends a bounded in-flight block window as a single write. */
void Wire::Request(
    std::uint32_t index,
    std::uint32_t first,
    std::uint32_t last,
    std::uint32_t pieceSize) {
    outgoing_.resize((last - first) * 17);
    for (auto block = first; block < last; ++block) {
        auto* const frame  = outgoing_.data() + (block - first) * 17;
        const auto  offset = block * kBlockLength;
        StoreU32(frame, 13);
        frame[4] = 6;
        StoreU32(frame + 5, index);
        StoreU32(frame + 9, offset);
        StoreU32(frame + 13, std::min(kBlockLength, pieceSize - offset));
    }
    socket_.Write(outgoing_, stop_);
}

}
