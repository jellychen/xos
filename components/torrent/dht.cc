/**
 * @file dht.cc
 * @brief Implements bounded BEP 5 get_peers lookups over KRPC.
 */

#include "dht.h"

#include "bencode.h"
#include "compact-peer.h"
#include "socket.h"
#include "wire.h"

#include <algorithm>
#include <chrono>
#include <future>
#include <random>
#include <set>
#include <utility>

namespace XOS::Torrent::Detail {

namespace {

using namespace std::chrono_literals;

/**
 * @brief Contact and unsigned XOR distance to the target key.
 */
struct Contact {
    /**
     * @brief Contact endpoint.
     */
    Peer endpoint_;
    /**
     * @brief Distance used to prioritize the next queries.
     */
    std::array<unsigned char, 20> distance_{};
};

/**
 * @brief Reads the compact node list from a DHT response.
 * @param output Contact candidates to extend.
 * @param data Wire-format node list.
 * @param stride Length of a node id and its compact endpoint.
 * @param target Target used to calculate contact distance.
 */
void AddContacts(
    std::vector<Contact>& output,
    std::string_view      data,
    std::size_t           stride,
    const Digest&         target) {
    if (data.size() % stride != 0) {
        return;
    }
    while (data.size() >= stride && output.size() < 32) {
        Contact contact;
        contact.endpoint_ = DecodePeer(data.substr(20, stride - 20));
        if (contact.endpoint_.port_ != 0) {
            for (std::size_t i = 0; i < contact.distance_.size(); ++i) {
                contact.distance_[i] = static_cast<unsigned char>(data[i] ^ target[i]);
            }
            output.push_back(std::move(contact));
        }
        data.remove_prefix(stride);
    }
}

/**
 * @brief Sends one get_peers request and decodes a matching node response.
 * @param endpoint Bootstrap host or numeric DHT node.
 * @param hash Target swarm.
 * @param id Local node id.
 * @param stop Transfer cancellation flag.
 * @return Discovered peers and closer contacts.
 */
std::pair<std::vector<Peer>, std::vector<Contact>>
Query(const Peer& endpoint, const Digest& hash, const Digest& id, const std::atomic_bool& stop) {
    auto                socket = Socket::Connect(endpoint, stop, true, false);
    std::array<char, 4> transaction{};
    StoreU32(transaction.data(), std::random_device{}());
    std::string request = "d1:ad2:id20:";
    request.append(id.data(), id.size());
    request += "9:info_hash20:";
    request.append(hash.data(), hash.size());
    request += "e1:q9:get_peers2:roi1e1:t4:";
    request.append(transaction.data(), transaction.size());
    request += "1:y1:qe";
    socket.Write(request, stop);

    std::array<char, 2048> reply;
    const auto             length = socket.ReadSome(reply, stop, 1200ms);
    const Bencode          decoded({reply.data(), length});
    if (decoded.At(decoded.Find(1, "y")).text_ != "r" ||
        decoded.At(decoded.Find(1, "t")).text_ !=
            std::string_view(transaction.data(), transaction.size())) {
        return {};
    }
    const auto        response = decoded.Find(1, "r");
    const auto        values   = decoded.Find(response, "values");
    std::vector<Peer> peers;
    if (decoded.At(values).kind_ == Kind::LIST) {
        for (auto item = values + 1; item < decoded.At(values).next_;
             item      = decoded.At(item).next_) {
            const auto endpointBytes = decoded.At(item).text_;
            if (endpointBytes.size() == 6 || endpointBytes.size() == 18) {
                auto peer = DecodePeer(endpointBytes);
                if (peer.port_ != 0) {
                    peers.push_back(std::move(peer));
                }
            }
        }
    }
    std::vector<Contact> contacts;
    AddContacts(contacts, decoded.At(decoded.Find(response, "nodes")).text_, 26, hash);
    AddContacts(contacts, decoded.At(decoded.Find(response, "nodes6")).text_, 38, hash);
    return {std::move(peers), std::move(contacts)};
}

}

/**
 * @brief Queries the bootstrap hosts and follows a bounded set of closer contacts.
 * @param hash Target swarm hash.
 * @param nodeId Local node identity.
 * @param bootstrap Initial resolver addresses.
 * @param stop Transfer cancellation flag.
 * @return Discovered peers.
 */
std::vector<Peer> LookupDht(
    const Digest&           hash,
    const Digest&           nodeId,
    std::span<const Peer>   bootstrap,
    const std::atomic_bool& stop) {
    std::vector<Contact>                            pending;
    std::set<std::pair<std::string, std::uint16_t>> visited;
    for (const auto& endpoint : bootstrap) {
        pending.push_back({endpoint});
    }

    std::vector<Peer> peers;
    for (unsigned round = 0; round < 5 && !pending.empty() && !stop.load(); ++round) {
        std::vector<std::future<std::pair<std::vector<Peer>, std::vector<Contact>>>> requests;
        for (std::size_t index = 0; index < pending.size() && requests.size() < 4; ++index) {
            const auto& endpoint = pending[index].endpoint_;
            if (!visited.emplace(endpoint.address_, endpoint.port_).second) {
                continue;
            }
            requests.emplace_back(std::async(std::launch::async, [&, endpoint] {
                return Query(endpoint, hash, nodeId, stop);
            }));
        }

        for (auto& response : requests) {
            try {
                auto [found, contacts] = response.get();
                for (auto& peer : found) {
                    peers.push_back(std::move(peer));
                }
                for (auto& contact : contacts) {
                    pending.push_back(std::move(contact));
                }
            } catch (const std::exception&) {
                // An unanswered query does not invalidate other contacts in the same wave.
            }
        }
        if (!peers.empty()) {
            break;
        }
        std::erase_if(pending, [&visited](const Contact& contact) {
            const auto& endpoint = contact.endpoint_;
            return visited.contains({endpoint.address_, endpoint.port_});
        });
        std::sort(pending.begin(), pending.end(), [](const Contact& left, const Contact& right) {
            return left.distance_ < right.distance_;
        });
    }
    return peers;
}

}
