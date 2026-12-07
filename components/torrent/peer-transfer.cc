/**
 * @file peer-transfer.cc
 * @brief Implements BEP 3 block exchange and BEP 9 metadata exchange.
 */

#include "peer-transfer.h"

#include "bencode.h"

#include <algorithm>
#include <cstring>
#include <optional>
#include <stdexcept>
#include <utility>

namespace XOS::Torrent::Detail {

namespace {

/** @brief Opens a connection and checks that the remote peer uses the requested info hash. */
Socket OpenPeer(
    const Peer&   endpoint,
    const Digest& hash,
    const Digest& id,
    StopSignal    stop,
    bool&         extensions) {
    auto socket = Socket::Connect(endpoint, stop);
    SendHandshake(socket, stop, hash, id);
    const auto reply = ReceiveHandshake(socket, stop);
    if (reply.hash_ != hash || reply.peer_ == id) {
        throw std::runtime_error("Peer returned an incompatible BitTorrent handshake");
    }
    extensions = reply.extensions_;
    return socket;
}

/** @brief Reads a named integer from an extension header, or returns minus one when absent. */
std::int64_t Integer(const Bencode& message, std::size_t entry, std::string_view name) {
    const auto& value = message.At(message.Find(entry, name));
    return value.kind_ == Kind::INTEGER ? value.integer_ : -1;
}

/** @brief Applies choke and availability messages to the state of an outgoing peer. */
void ApplyControl(std::string_view frame, std::string& bits, bool& choked, std::size_t pieces) {
    if (frame.empty()) {
        return;
    }
    if (frame.front() == 0) {
        choked = true;
    } else if (frame.front() == 1) {
        choked = false;
    } else if (frame.front() == 4 && frame.size() == 5) {
        const auto index = LoadU32(frame.data() + 1);
        if (index < pieces) {
            bits[index / 8] |= static_cast<char>(0x80 >> (index % 8));
        }
    } else if (frame.front() == 5 && frame.size() == bits.size() + 1) {
        bits.assign(frame.substr(1));
    }
}

/** @brief Receives one piece into a reused buffer using pipelined block requests. */
void ReadPiece(
    Wire&           wire,
    std::uint32_t   index,
    std::span<char> data,
    std::string&    bits,
    bool&           choked,
    std::size_t     pieces) {
    const auto size   = static_cast<std::uint32_t>(data.size());
    const auto blocks = (size + kBlockLength - 1) / kBlockLength;
    for (std::uint32_t first = 0; first < blocks;) {
        constexpr std::uint32_t kWindow = 32;
        const auto              last    = std::min(first + kWindow, blocks);
        wire.Request(index, first, last, size);
        std::uint32_t received = 0;
        const auto    expected = (std::uint64_t{1} << (last - first)) - 1;
        while (received != expected) {
            const auto frame = wire.Read();
            if (frame.size() < 9 || frame.front() != 7) {
                ApplyControl(frame, bits, choked, pieces);
                if (choked) {
                    throw std::runtime_error("Peer choked an active request window");
                }
                continue;
            }
            const auto offset = LoadU32(frame.data() + 5);
            const auto block  = offset / kBlockLength;
            if (LoadU32(frame.data() + 1) != index || offset % kBlockLength != 0 || block < first ||
                block >= last || frame.size() != 9 + std::min(kBlockLength, size - offset)) {
                continue;
            }
            const auto flag = std::uint32_t{1} << (block - first);
            if ((received & flag) == 0) {
                std::memcpy(data.data() + offset, frame.data() + 9, frame.size() - 9);
                received |= flag;
            }
        }
        first = last;
    }
}

/** @brief Replies to a valid ut_metadata request, using the peer's advertised id. */
void ServeInfo(Wire& wire, std::string_view frame, char extension, std::string_view info) {
    const Bencode request(frame.substr(2));
    const auto    index = Integer(request, 1, "piece");
    if (Integer(request, 1, "msg_type") != 0 || index < 0 ||
        static_cast<std::uint64_t>(index) >= (info.size() + kBlockLength - 1) / kBlockLength) {
        return;
    }
    std::string payload(1, extension);
    payload += "d8:msg_typei1e5:piecei" + std::to_string(index) + "e10:total_sizei" +
               std::to_string(info.size()) + "ee";
    payload += info.substr(static_cast<std::size_t>(index) * kBlockLength, kBlockLength);
    wire.Send(20, payload);
}

}

/** @brief Obtains the magnet metadata and validates its exact v1 SHA-1 digest. */
std::string FetchInfo(
    const Peer&             endpoint,
    const Digest&           hash,
    const Digest&           id,
    const std::atomic_bool& stop) {
    bool extensions = false;
    auto socket     = OpenPeer(endpoint, hash, id, stop, extensions);
    if (!extensions) {
        throw std::runtime_error("Peer does not advertise metadata exchange");
    }
    Wire wire(std::move(socket), stop);
    wire.AdvertiseMetadata(0);

    std::int64_t extension = -1;
    std::int64_t total     = -1;
    for (unsigned message = 0; message < 64 && extension < 0; ++message) {
        const auto frame = wire.Read();
        if (frame.size() >= 2 && frame[0] == 20 && frame[1] == 0) {
            const Bencode offer(frame.substr(2));
            extension = Integer(offer, offer.Find(1, "m"), "ut_metadata");
            total     = Integer(offer, 1, "metadata_size");
        }
    }
    if (extension <= 0 || extension > 255 || total <= 0 ||
        static_cast<std::uint64_t>(total) > kMetadataLimit) {
        throw std::runtime_error("Peer did not offer supported magnet metadata");
    }

    std::string result(static_cast<std::size_t>(total), '\0');
    for (std::size_t offset = 0; offset < result.size(); offset += kBlockLength) {
        const auto  index = offset / kBlockLength;
        std::string request(1, static_cast<char>(extension));
        request += "d8:msg_typei0e5:piecei" + std::to_string(index) + "ee";
        wire.Send(20, request);

        bool received = false;
        for (unsigned message = 0; message < 64 && !received; ++message) {
            const auto frame = wire.Read();
            if (frame.size() < 2 || frame[0] != 20 || frame[1] != 1) {
                continue;
            }
            const Bencode header(frame.substr(2));
            if (Integer(header, 1, "piece") != static_cast<std::int64_t>(index)) {
                continue;
            }
            const auto data = frame.substr(2 + header.At(1).encoded_.size());
            if (Integer(header, 1, "msg_type") != 1 || Integer(header, 1, "total_size") != total ||
                data.size() != std::min<std::size_t>(kBlockLength, result.size() - offset)) {
                throw std::runtime_error("Peer rejected or returned invalid magnet metadata");
            }
            std::memcpy(result.data() + offset, data.data(), data.size());
            received = true;
        }
        if (!received) {
            throw std::runtime_error("Peer did not return a requested metadata block");
        }
    }
    if (Sha1(result) != hash) {
        throw std::runtime_error("Magnet metadata info hash mismatch");
    }
    return result;
}

/** @brief Downloads verified pieces offered by an outgoing peer. */
void DownloadPieces(const Peer& endpoint, const Digest& id, Swarm& swarm, Job& job) {
    bool             extensions = false;
    const StopSignal stop(job.StopFlag(), &swarm.DoneFlag());
    auto             socket = OpenPeer(endpoint, swarm.meta_.hash_, id, stop, extensions);
    Wire             wire(std::move(socket), stop);
    if (extensions) {
        wire.AdvertiseMetadata(0);
    }
    wire.Send(2);
    const auto  pieces = swarm.meta_.PieceCount();
    std::string bits((pieces + 7) / 8, '\0');
    std::string payload;
    bool        choked = true;
    std::size_t cursor = 0;

    job.AddPeer(1);
    try {
        while (!job.StopFlag().load() && !swarm.IsComplete()) {
            const auto index = choked ? std::nullopt : swarm.Claim(bits, cursor);
            if (!index) {
                if (!choked && bits.find_first_not_of('\0') != bits.npos) {
                    break;
                }
                ApplyControl(wire.Read(), bits, choked, pieces);
                continue;
            }
            try {
                payload.resize(swarm.meta_.PieceSize(*index));
                ReadPiece(wire, *index, payload, bits, choked, pieces);
                if (!swarm.meta_.Verify(*index, payload)) {
                    throw std::runtime_error("Torrent peer sent a corrupt piece");
                }
                if (job.StopFlag().load()) {
                    swarm.Release(*index);
                    break;
                }
                try {
                    swarm.Save(job, *index, payload);
                } catch (...) {
                    job.Close(std::current_exception());
                    throw;
                }
            } catch (...) {
                swarm.Release(*index);
                throw;
            }
        }
    } catch (...) {
        job.AddPeer(-1);
        throw;
    }
    job.AddPeer(-1);
}

/** @brief Exchanges metadata and serves bounded blocks for a held seed. */
void SeedPeer(
    Socket&&                socket,
    const Handshake&        handshake,
    const Digest&           id,
    Swarm&                  swarm,
    const std::atomic_bool& stop) {
    SendHandshake(socket, stop, handshake.hash_, id);
    Wire        wire(std::move(socket), stop);
    const auto  pieces = swarm.meta_.PieceCount();
    std::string bits((pieces + 7) / 8, static_cast<char>(0xff));
    if (pieces % 8 != 0) {
        bits.back() = static_cast<char>((0xff << (8 - pieces % 8)) & 0xff);
    }
    if (!bits.empty()) {
        wire.Send(5, bits);
    }
    if (handshake.extensions_) {
        wire.AdvertiseMetadata(swarm.meta_.info_.size());
    }
    wire.Send(1);
    std::string response;
    char        metadataId = 0;
    while (!stop.load()) {
        const auto request = wire.Read();
        if (request.size() >= 2 && request[0] == 20) {
            if (request[1] == 0) {
                const Bencode hello(request.substr(2));
                const auto    offered = Integer(hello, hello.Find(1, "m"), "ut_metadata");
                if (offered > 0 && offered <= 255) {
                    metadataId = static_cast<char>(offered);
                }
            } else if (request[1] == 1 && metadataId != 0) {
                ServeInfo(wire, request, metadataId, swarm.meta_.info_);
            }
            continue;
        }
        if (request.size() != 13 || request.front() != 6) {
            continue;
        }
        const auto index  = LoadU32(request.data() + 1);
        const auto offset = LoadU32(request.data() + 5);
        const auto length = LoadU32(request.data() + 9);
        if (index >= pieces || length == 0 || length > kBlockLength ||
            static_cast<std::uint64_t>(offset) + length > swarm.meta_.PieceSize(index)) {
            continue;
        }

        response.resize(8 + length);
        StoreU32(response.data(), index);
        StoreU32(response.data() + 4, offset);
        const auto absolute = static_cast<std::int64_t>(index) * swarm.meta_.piece_length_ + offset;
        if (!swarm.storage_.Read(absolute, std::span(response).subspan(8))) {
            throw std::runtime_error("Seed payload is no longer available");
        }
        wire.Send(7, response);
    }
}

}
