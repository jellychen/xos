/**
 * @file tracker.cc
 * @brief Encodes tracker announces and decodes compact and dictionary peer lists.
 */

#include "tracker.h"

#include "bencode.h"
#include "metainfo.h"
#include "wire.h"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <random>
#include <stdexcept>

namespace XOS::Torrent::Detail {

namespace {

using namespace std::chrono_literals;

/** @brief Percent-encodes every byte of a tracker identity string. */
std::string Escape(const Digest& digest) {
    constexpr std::string_view kHex = "0123456789ABCDEF";
    std::string                text;
    text.reserve(3 * digest.size());
    for (const unsigned char byte : digest) {
        text += '%';
        text += kHex[byte >> 4];
        text += kHex[byte & 15];
    }
    return text;
}

/** @brief Parses compact tracker endpoints while ignoring invalid zero ports. */
void ReadCompact(std::vector<Peer>& peers, std::string_view bytes, unsigned length) {
    const auto stride = length + 2;
    if (bytes.size() % stride != 0) {
        throw std::runtime_error("Invalid compact tracker peer response");
    }
    while (bytes.size() >= stride && peers.size() < 256) {
        std::string address;
        if (length == 4) {
            for (unsigned index = 0; index < length; ++index) {
                if (index != 0) {
                    address += '.';
                }
                address += std::to_string(static_cast<unsigned char>(bytes[index]));
            }
        } else {
            for (unsigned index = 0; index < length; index += 2) {
                char       word[4];
                const auto value = static_cast<unsigned char>(bytes[index]) * 256 +
                                   static_cast<unsigned char>(bytes[index + 1]);
                const auto token = std::to_chars(word, word + sizeof(word), value, 16);
                if (index != 0) {
                    address += ':';
                }
                address.append(word, token.ptr);
            }
        }
        const auto port = static_cast<std::uint16_t>(
            static_cast<unsigned char>(bytes[length]) * 256 +
            static_cast<unsigned char>(bytes[length + 1]));
        if (port != 0) {
            peers.push_back({std::move(address), port});
        }
        bytes.remove_prefix(stride);
    }
}

/** @brief Converts a bencoded HTTP tracker response to endpoints. */
std::vector<Peer> DecodeReply(std::string_view body) {
    const Bencode response(body);
    if (response.At(1).kind_ != Kind::DICTIONARY || response.Find(1, "failure reason") != 0) {
        throw std::runtime_error("Torrent tracker rejected the announce");
    }
    std::vector<Peer> peers;
    const auto        entry = response.Find(1, "peers");
    const auto&       list  = response.At(entry);
    if (list.kind_ == Kind::STRING) {
        ReadCompact(peers, list.text_, 4);
    } else if (list.kind_ == Kind::LIST) {
        for (auto item = entry + 1; item < list.next_ && peers.size() < 256;
             item      = response.At(item).next_) {
            const auto address = response.At(response.Find(item, "ip")).text_;
            const auto port    = response.At(response.Find(item, "port")).integer_;
            if (!address.empty() && port > 0 && port <= 65535) {
                peers.push_back({std::string(address), static_cast<std::uint16_t>(port)});
            }
        }
    }
    const auto& ipv6 = response.At(response.Find(1, "peers6"));
    if (ipv6.kind_ == Kind::STRING) {
        ReadCompact(peers, ipv6.text_, 16);
    }
    return peers;
}

/** @brief Removes HTTP chunk framing from a bounded tracker body. */
std::string ReadChunks(std::string_view body) {
    std::string result;
    while (!body.empty()) {
        const auto end = body.find("\r\n");
        if (end == body.npos) {
            break;
        }
        auto size          = body.substr(0, end);
        size               = size.substr(0, size.find(';'));
        std::size_t length = 0;
        const auto  parsed = std::from_chars(size.data(), size.data() + size.size(), length, 16);
        if (parsed.ec != std::errc{} || parsed.ptr != size.data() + size.size()) {
            break;
        }
        body.remove_prefix(end + 2);
        if (length == 0) {
            return result;
        }
        if (length > body.size() || !body.substr(length).starts_with("\r\n")) {
            break;
        }
        result.append(body.substr(0, length));
        body.remove_prefix(length + 2);
    }
    throw std::runtime_error("Invalid chunked tracker reply");
}

/** @brief Performs one HTTP announce and validates the bounded response. */
std::vector<Peer> AnnounceHttp(
    std::string_view        authority,
    std::string_view        path,
    const Peer&             endpoint,
    const Announce&         state,
    const std::atomic_bool& stop) {
    auto        socket = Socket::Connect(endpoint, stop, false, false);
    std::string query(path);
    query += path.find('?') == path.npos ? '?' : '&';
    query += "info_hash=" + Escape(state.hash_) + "&peer_id=" + Escape(state.peer_) +
             "&port=" + std::to_string(state.port_) + "&left=" + std::to_string(state.left_) +
             "&uploaded=0&downloaded=0&compact=1&numwant=80";
    const auto request = "GET " + query + " HTTP/1.0\r\nHost: " + std::string(authority) +
                         "\r\nConnection: close\r\nUser-Agent: XOS-Torrent/0.1\r\n\r\n";
    socket.Write(request, stop);
    std::string            response;
    std::array<char, 8192> block;
    for (;;) {
        const auto bytes = socket.ReadSome(block, stop, 4s);
        if (bytes == 0) {
            break;
        }
        response.append(block.data(), bytes);
        if (response.size() > 512 * 1024) {
            throw std::runtime_error("Tracker reply exceeds the supported size");
        }
    }
    const std::string_view view(response);
    const auto             end = view.find("\r\n\r\n");
    if (end == view.npos || !view.starts_with("HTTP/1.") || view.substr(9, 4) != "200 ") {
        throw std::runtime_error("Unsupported HTTP tracker reply");
    }
    auto headers = response.substr(0, end);
    for (auto& byte : headers) {
        if (byte >= 'A' && byte <= 'Z') {
            byte += 'a' - 'A';
        }
    }
    const auto body = view.substr(end + 4);
    if (headers.find("\r\ntransfer-encoding: chunked") != std::string::npos) {
        return DecodeReply(ReadChunks(body));
    }
    return DecodeReply(body);
}

/** @brief Performs BEP 15 connection and announce exchanges with matched transaction ids. */
std::vector<Peer>
AnnounceUdp(const Peer& endpoint, const Announce& state, const std::atomic_bool& stop) {
    auto                 socket = Socket::Connect(endpoint, stop, true, false);
    std::random_device   random;
    const auto           first  = static_cast<std::uint32_t>(random());
    const auto           second = static_cast<std::uint32_t>(random());
    std::array<char, 16> connect{};
    StoreU64(connect.data(), 0x41727101980);
    StoreU32(connect.data() + 12, first);
    socket.Write(connect, stop);

    std::array<char, 8192> reply;
    const auto             connectSize = socket.ReadSome(reply, stop, 3s);
    if (connectSize < 16 || LoadU32(reply.data()) != 0 || LoadU32(reply.data() + 4) != first) {
        throw std::runtime_error("Invalid UDP tracker connection reply");
    }

    std::array<char, 98> announce{};
    std::copy_n(reply.data() + 8, 8, announce.data());
    StoreU32(announce.data() + 8, 1);
    StoreU32(announce.data() + 12, second);
    std::copy(state.hash_.begin(), state.hash_.end(), announce.begin() + 16);
    std::copy(state.peer_.begin(), state.peer_.end(), announce.begin() + 36);
    StoreU64(announce.data() + 64, state.left_);
    StoreU32(announce.data() + 88, static_cast<std::uint32_t>(random()));
    StoreU32(announce.data() + 92, 80);
    announce[96] = static_cast<char>(state.port_ >> 8);
    announce[97] = static_cast<char>(state.port_);
    socket.Write(announce, stop);
    const auto size = socket.ReadSome(reply, stop, 3s);
    if (size < 20 || LoadU32(reply.data()) != 1 || LoadU32(reply.data() + 4) != second) {
        throw std::runtime_error("Invalid UDP tracker announce reply");
    }
    std::vector<Peer> peers;
    ReadCompact(peers, {reply.data() + 20, size - 20}, socket.IsIPv6() ? 16 : 4);
    return peers;
}

}

/** @brief Selects the supported tracker transport and parses its URL authority. */
std::vector<Peer>
Discover(std::string_view url, const Announce& state, const std::atomic_bool& stop) {
    const bool udp = url.starts_with("udp://");
    if ((!udp && !url.starts_with("http://")) || url.size() > 8192 ||
        std::any_of(url.begin(), url.end(), [](unsigned char byte) { return byte < 33; })) {
        return {};
    }
    url.remove_prefix(udp ? 6 : 7);
    url                  = url.substr(0, url.find('#'));
    const auto pathAt    = url.find_first_of("/?");
    const auto authority = url.substr(0, pathAt);
    if (authority.empty() || authority.find('@') != authority.npos) {
        return {};
    }
    const auto lastColon = authority.rfind(':');
    const auto bracket   = authority.rfind(']');
    const auto hasPort =
        lastColon != authority.npos && (bracket == authority.npos || lastColon > bracket);
    auto path = pathAt == url.npos ? std::string("/") : std::string(url.substr(pathAt));
    if (path.front() == '?') {
        path.insert(path.begin(), '/');
    }
    const auto endpoint =
        ReadEndpoint(hasPort ? std::string(authority) : std::string(authority) + ":80");
    return udp ? AnnounceUdp(endpoint, state, stop)
               : AnnounceHttp(authority, path, endpoint, state, stop);
}

}
