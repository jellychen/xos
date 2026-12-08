/**
 * @file node.h
 * @brief Public snapshot of a memberlist node.
 */

#ifndef XOS_MEMBERLIST_NODE_H
#define XOS_MEMBERLIST_NODE_H

#include "address.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace XOS::Memberlist {

/**
 * @brief Membership state values on the wire.
 */
enum class State : std::uint8_t {
    ALIVE,    ///< Member can participate.
    SUSPECT,  ///< Member has a pending failure confirmation.
    DEAD,     ///< Member failed its suspicion deadline.
    LEFT,     ///< Member explicitly left.
};

/**
 * @brief Owns the advertised state of one membership entry.
 */
struct Node {
    /**
     * @brief Unique node name within the cluster.
     */
    std::string name_;

    /**
     * @brief Endpoint the node advertises to other members.
     */
    Address address_;

    /**
     * @brief Arbitrary application metadata, up to 512 bytes.
     */
    std::vector<std::uint8_t> metadata_;

    /**
     * @brief Core minimum, maximum, current, followed by delegate versions.
     */
    std::array<std::uint8_t, 6> versions_{1, 5, 2, 0, 0, 0};

    /**
     * @brief Monotonically increasing version of the node advertisement.
     */
    std::uint32_t incarnation_ = 0;

    /**
     * @brief Latest known membership state.
     */
    State state_ = State::ALIVE;
};

}

#endif
