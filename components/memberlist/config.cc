/**
 * @file config.cc
 * @brief Builds timing presets for LAN, loopback and WAN peers.
 */

#include "config.h"

namespace XOS::Memberlist {

using namespace std::chrono_literals;

/**
 * @brief Initializes the default LAN profile.
 * @param name Unique cluster name.
 * @return LAN timing and wildcard bind settings.
 */
Config Config::DefaultLANConfig(std::string_view name) {
    // Copy the name so the caller need not retain the view.
    Config config;
    config.name_ = name;
    return config;
}

/**
 * @brief Adjusts the LAN profile for local peers.
 * @param name Unique cluster name.
 * @return Local timing and a loopback bind address.
 */
Config Config::DefaultLocalConfig(std::string_view name) {
    // Loopback can use shorter deadlines, fewer retries, and more frequent gossip.
    Config config                 = DefaultLANConfig(name);
    config.bind_                  = Address::Parse("127.0.0.1", 7946);
    config.tcp_timeout_           = 1s;
    config.indirect_checks_       = 1;
    config.retransmit_multiplier_ = 2;
    config.suspicion_multiplier_  = 3;
    config.push_pull_interval_    = 15s;
    config.probe_timeout_         = 200ms;
    config.gossip_interval_       = 100ms;
    config.gossip_to_dead_time_   = 15s;
    return config;
}

/**
 * @brief Extends time budgets for high-latency links.
 * @param name Unique cluster name.
 * @return WAN timing and wildcard bind settings.
 */
Config Config::DefaultWANConfig(std::string_view name) {
    // Longer delays accommodate direct and indirect probes across networks.
    Config config                = DefaultLANConfig(name);
    config.tcp_timeout_          = 30s;
    config.suspicion_multiplier_ = 6;
    config.push_pull_interval_   = 60s;
    config.probe_timeout_        = 3s;
    config.probe_interval_       = 5s;
    config.gossip_nodes_         = 4;
    config.gossip_interval_      = 500ms;
    config.gossip_to_dead_time_  = 60s;
    return config;
}

}
