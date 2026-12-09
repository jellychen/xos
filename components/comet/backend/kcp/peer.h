/**
 * @file peer.h
 * @brief Owns KCP protocol state and identifies native UDP peers.
 */

#ifndef XOS_COMET_BACKEND_KCP_PEER_H
#define XOS_COMET_BACKEND_KCP_PEER_H

#include "../stream-transport.h"

#include <ikcp.h>

#include <array>

namespace XOS::Comet::Detail {

/**
 * @brief Canonical remote address, scope, port, and KCP conversation key.
 */
using DatagramKey = std::array<char, 27>;

/**
 * @brief Hash the canonical bytes without allocating key strings.
 */
class DatagramHash {
public:

    /**
     * @brief Hash one lookup key.
     * @param key Canonical endpoint.
     * @return Hash value.
     */
    std::size_t operator()(const DatagramKey& key) const noexcept {
        return std::hash<std::string_view>{}({key.data(), key.size()});
    }
};

/**
 * @brief State for one KCP byte stream.
 */
struct KcpPeer {
    /**
     * @brief Conversation ownership, including KCP retransmission buffers.
     */
    std::unique_ptr<ikcpcb, decltype(&ikcp_release)> kcp_{nullptr, &ikcp_release};
    /**
     * @brief Native UDP handle borrowed by this peer.
     */
    uv_udp_t* socket_ = nullptr;
    /**
     * @brief Remote endpoint and canonical lookup key.
     */
    sockaddr_storage address_{};
    DatagramKey      key_{};
    /**
     * @brief Stable generation and outstanding retransmission alarm.
     */
    std::uint64_t id_    = 0;
    Loop::TimerId timer_ = Loop::no_timer_;
    /**
     * @brief Per-conversation queued segment charge accounted against the transport budget.
     */
    std::size_t send_charge_ = 0;
    /**
     * @brief Deadline to finish sending a rejection, or zero for a live stream.
     */
    std::uint64_t closing_at_ = 0;
    /**
     * @brief True when the peer shares the server's listener socket.
     */
    bool incoming_ = false;
};

}  // namespace XOS::Comet::Detail

#endif
