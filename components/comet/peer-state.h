/**
 * @file peer-state.h
 * @brief Holds the protocol state and deadlines for one connection generation.
 */

#ifndef XOS_COMET_PEER_STATE_H
#define XOS_COMET_PEER_STATE_H

#include "client/dial-state.h"
#include "protocol/parser.h"

namespace XOS::Comet::Detail {

/**
 * @brief Describes one connection independently of its native socket.
 */
struct PeerState {
    /**
     * @brief Current connection phase and legal next commands.
     */
    enum class Phase {
        /**
         * @brief DNS or transport connection is in progress.
         */
        DIALING,
        /**
         * @brief Await either the initial authentication frame or its reply.
         */
        AUTH,
        /**
         * @brief An authenticated candidate can measure HELLO before joining the online map.
         */
        PROBE,
        /**
         * @brief A measured client candidate is waiting to be selected.
         */
        STANDBY,
        /**
         * @brief The client is waiting for selected candidate activation.
         */
        ACTIVATING,
        /**
         * @brief Authentication finished and the session is online.
         */
        ONLINE,
    };

    /**
     * @brief Stable ID, application framing, and primary deadline.
     */
    std::uint64_t id_ = 0;
    Parser        parser_;
    Loop::TimerId timer_ = Loop::no_timer_;
    Phase         phase_ = Phase::DIALING;
    /**
     * @brief Session identity and negotiated local or remote port.
     */
    std::string   session_;
    std::uint16_t local_port_ = 0;
    std::uint16_t peer_port_  = 0;
    /**
     * @brief Intrusive online order used for bounded broadcast turns.
     */
    PeerState*    previous_online_ = nullptr;
    PeerState*    next_online_     = nullptr;
    std::uint64_t online_epoch_    = 0;
    /**
     * @brief Outstanding heartbeat sequence, zero when no pong is pending.
     */
    std::uint32_t ping_ = 0;
    /**
     * @brief Client-only resolution, endpoint and diagnostics. Null on the server.
     */
    std::unique_ptr<DialState> dial_;
    /**
     * @brief Whether the first heartbeat completed.
     */
    bool received_pong_ = false;
    /**
     * @brief Whether this connection is measuring a candidate before coming online.
     */
    bool candidate_ = false;
};

}  // namespace XOS::Comet::Detail

#endif
