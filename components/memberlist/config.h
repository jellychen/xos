/**
 * @file config.h
 * @brief Environment presets and policy for an independent memberlist node.
 */

#ifndef XOS_MEMBERLIST_CONFIG_H
#define XOS_MEMBERLIST_CONFIG_H

#include "node.h"

#include <chrono>
#include <cstddef>
#include <functional>
#include <span>

namespace XOS::Memberlist {

/**
 * @brief Parameters copied into a node at creation.
 */
struct Config {
    /**
     * @brief Unique cluster name of this node.
     */
    std::string name_;

    /**
     * @brief Shared native bind endpoint for TCP and UDP.
     */
    Address bind_{
        {0, 0, 0, 0},
        4,
        7946
    };

    /**
     * @brief Override of the advertised IP and port. Zero fields inherit from the backend.
     */
    Address advertise_;

    /**
     * @brief Initial application metadata, limited to 512 bytes.
     */
    std::vector<std::uint8_t> metadata_;

    /**
     * @brief State appended to push/pull exchanges and returned in remote state events.
     */
    std::vector<std::uint8_t> local_state_;

    /**
     * @brief Application bytes included in ping acknowledgements.
     */
    std::vector<std::uint8_t> ack_payload_;

    /**
     * @brief Optional cluster label, up to 255 bytes.
     */
    std::string label_;

    /**
     * @brief Core wire version and the delegate minimum, maximum and current versions.
     */
    std::uint8_t                protocol_version_ = 2;
    std::array<std::uint8_t, 3> delegate_versions_{};

    /**
     * @brief Upper bound for native connect and stream exchanges.
     */
    std::chrono::milliseconds tcp_timeout_{10000};

    /**
     * @brief Time to wait for a direct acknowledgement before using indirect probes.
     */
    std::chrono::milliseconds probe_timeout_{500};

    /**
     * @brief Base interval between failure probes. Zero turns periodic probing off.
     */
    std::chrono::milliseconds probe_interval_{1000};

    /**
     * @brief Period of dedicated gossip sends. Zero turns dedicated gossip off.
     */
    std::chrono::milliseconds gossip_interval_{200};

    /**
     * @brief Base anti-entropy interval. Zero turns periodic push/pull off.
     */
    std::chrono::milliseconds push_pull_interval_{30000};

    /**
     * @brief How long to include recently dead nodes in the gossip fanout.
     */
    std::chrono::milliseconds gossip_to_dead_time_{30000};

    /**
     * @brief Time before the address of a dead name may be reclaimed. Zero disables reclamation.
     */
    std::chrono::milliseconds dead_node_reclaim_time_{0};

    /**
     * @brief Number of helper probes and peers selected per gossip round.
     */
    unsigned indirect_checks_ = 3;
    unsigned gossip_nodes_    = 3;

    /**
     * @brief Base multipliers for retransmission count, minimum suspicion, maximum suspicion.
     */
    unsigned retransmit_multiplier_    = 4;
    unsigned suspicion_multiplier_     = 4;
    unsigned suspicion_max_multiplier_ = 6;

    /**
     * @brief Maximum local-health backoff factor for probing.
     */
    unsigned awareness_max_multiplier_ = 8;

    /**
     * @brief Maximum outgoing packet bytes, retained events, and queued gossip records.
     */
    std::size_t udp_buffer_size_ = 1400;
    std::size_t event_limit_     = 1024;
    std::size_t broadcast_limit_ = 1024;

    /**
     * @brief Enables outbound compression and TCP fallback for periodic failure probes.
     */
    bool enable_compression_ = true;
    bool enable_tcp_pings_   = true;

    /**
     * @brief Accepts labels removed by a trusted custom transport.
     */
    bool skip_inbound_label_check_ = false;

    /**
     * @brief Requires a nonempty target name for direct sends and seed joins.
     */
    bool require_node_names_ = false;

    /**
     * @brief Shared AES keys. The first key encrypts and all keys can decrypt received frames.
     */
    std::vector<std::vector<std::uint8_t>> keys_;

    /**
     * @brief Require encrypted inbound frames and encrypt outgoing frames during key rotation.
     */
    bool verify_incoming_ = true;
    bool verify_outgoing_ = true;

    /**
     * @brief Optional cryptographic entropy provider for restricted hosts.
     * @details Fill the whole buffer and report success, or fail without sending the frame.
     */
    std::function<bool(std::span<std::uint8_t>)> random_bytes_;

    /**
     * @brief Optional gates for source IP, alive announcements, and joining snapshots.
     * @details Gates run while polling. They must not reenter the memberlist or throw.
     */
    std::function<bool(const Address&)>        allow_address_;
    std::function<bool(const Node&)>           allow_alive_;
    std::function<bool(std::span<const Node>)> allow_merge_;

    /**
     * @brief Initializes LAN timing defaults.
     * @param name Unique node name, copied during construction.
     * @return Configuration using upstream LAN timing.
     */
    [[nodiscard]] static Config DefaultLANConfig(std::string_view name);

    /**
     * @brief Initializes loopback timing defaults.
     * @param name Unique node name, copied during construction.
     * @return Configuration bound to IPv4 loopback.
     */
    [[nodiscard]] static Config DefaultLocalConfig(std::string_view name);

    /**
     * @brief Initializes WAN timing defaults.
     * @param name Unique node name, copied during construction.
     * @return Configuration using upstream WAN timing.
     */
    [[nodiscard]] static Config DefaultWANConfig(std::string_view name);
};

}

#endif
