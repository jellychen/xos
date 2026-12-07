/**
 * @file peer-transfer.cc
 * @brief Implements BEP 3 block exchange and BEP 9 metadata exchange.
 */

#include "peer-transfer.h"

#include "bencode.h"
#include "piece-batch.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <stdexcept>
#include <utility>

namespace XOS::Torrent::Detail {

namespace {

using namespace std::chrono_literals;

/**
 * @brief Opens a connection and checks that the remote peer uses the requested info hash.
 */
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

/**
 * @brief Reads a named integer from an extension header, or returns minus one when absent.
 */
std::int64_t Integer(const Bencode& message, std::size_t entry, std::string_view name) {
    const auto& value = message.At(message.Find(entry, name));
    return value.kind_ == Kind::INTEGER ? value.integer_ : -1;
}

/**
 * @brief Updates peer availability, choke state, and its BEP 10 request limit.
 * @param frame Control or extension message.
 * @param bits Remote piece availability.
 * @param choked Whether the peer accepts requests.
 * @param pieces Valid piece count.
 * @param window Current number of outstanding requests the peer accepts.
 * @param windowLimit Local ceiling for the peer's request queue.
 */
void ApplyControl(
    std::string_view frame,
    std::string&     bits,
    bool&            choked,
    std::size_t      pieces,
    std::size_t&     window,
    std::size_t      windowLimit) {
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
    } else if (frame.size() >= 2 && frame[0] == 20 && frame[1] == 0) {
        const Bencode hello(frame.substr(2));
        const auto    advertised = Integer(hello, 1, "reqq");
        if (advertised > 0) {
            window = static_cast<std::size_t>(std::min<std::int64_t>(advertised, windowLimit));
        }
    }
}

/**
 * @brief Refills the request window as responses arrive and writes verified pieces immediately.
 * @param wire Peer socket and framing.
 * @param batch Storage and duplicate tracking for claimed pieces.
 * @param requests All block coordinates for the batch.
 * @param job Transfer receiving verified progress.
 * @param bits Remote piece availability.
 * @param choked Whether the remote peer accepts more requests.
 * @param pieces Valid piece count.
 * @param window Advertised maximum outstanding requests.
 * @param windowLimit Local ceiling for the peer's request queue.
 */
void ReadBatch(
    Wire&                         wire,
    PieceBatch&                   batch,
    std::span<const BlockRequest> requests,
    Job&                          job,
    std::string&                  bits,
    bool&                         choked,
    std::size_t                   pieces,
    std::size_t&                  window,
    std::size_t                   windowLimit) {
    std::size_t next     = 0;
    auto        deadline = std::chrono::steady_clock::now() + 60s;
    while (!choked && (next < requests.size() || batch.Outstanding() != 0)) {
        // Refill in groups to limit writes while keeping useful blocks in flight.
        const auto outstanding = batch.Outstanding();
        if (next < requests.size() && outstanding <= window / 2) {
            const auto count = std::min(window - outstanding, requests.size() - next);
            wire.Request(requests.subspan(next, count));
            batch.Sent(count);
            next += count;
        }
        if (std::chrono::steady_clock::now() >= deadline) {
            throw std::runtime_error("Peer stopped making progress on requested blocks");
        }
        const auto frame = wire.Read();
        if (batch.Accept(frame, job)) {
            deadline = std::chrono::steady_clock::now() + 60s;
        } else {
            ApplyControl(frame, bits, choked, pieces, window, windowLimit);
        }
    }
}

/**
 * @brief Replies to a valid ut_metadata request, using the peer's advertised id.
 */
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

/**
 * @brief Obtains the magnet metadata and validates its exact v1 SHA-1 digest.
 */
std::string FetchInfo(const Peer& endpoint, const Digest& hash, const Digest& id, StopSignal stop) {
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

/**
 * @brief Downloads verified pieces offered by an outgoing peer.
 * @param endpoint Remote address and port.
 * @param id Local peer identity.
 * @param swarm Shared scheduler and destination.
 * @param job Transfer state receiving verified progress.
 * @param windowLimit Local ceiling for the peer's request queue.
 */
void DownloadPieces(
    const Peer&   endpoint,
    const Digest& id,
    Swarm&        swarm,
    Job&          job,
    std::size_t   windowLimit) {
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
    PieceBatch  batch(swarm);
    bool        choked = true;
    std::size_t cursor = 0;
    // Keep a modest queue for peers that do not advertise a limit.
    std::size_t window = std::min(kDefaultBlockRequests, windowLimit);

    job.AddPeer(1);
    auto unchokeDeadline = std::chrono::steady_clock::now() + 60s;
    try {
        while (!stop.IsSet()) {
            if (choked) {
                if (std::chrono::steady_clock::now() >= unchokeDeadline) {
                    throw std::runtime_error("Peer did not resume accepting requests");
                }
                ApplyControl(wire.Read(), bits, choked, pieces, window, windowLimit);
                continue;
            }
            const auto requests = batch.Begin(bits, cursor, window);
            if (requests.empty()) {
                if (bits.find_first_not_of('\0') != bits.npos) {
                    break;
                }
                ApplyControl(wire.Read(), bits, choked, pieces, window, windowLimit);
                continue;
            }
            ReadBatch(wire, batch, requests, job, bits, choked, pieces, window, windowLimit);
            if (choked) {
                // A normal choke discards pending requests. Keep the connection for its next turn.
                batch.Release();
                unchokeDeadline = std::chrono::steady_clock::now() + 60s;
            }
        }
    } catch (...) {
        job.AddPeer(-1);
        throw;
    }
    job.AddPeer(-1);
}

/**
 * @brief Exchanges metadata and serves bounded blocks for a held seed.
 */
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
