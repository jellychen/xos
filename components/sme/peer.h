/**
 * @file peer.h
 * @brief Describe one live port in a discovery snapshot.
 */

#ifndef XOS_SME_PEER_H
#define XOS_SME_PEER_H

#include "types.h"

#include <string>

namespace XOS::Sme {

/**
 * @brief Describe one live port in a discovery snapshot.
 */
struct Peer {
    /**
     * @brief Unique port generation for the lifetime of the service.
     */
    std::uint64_t id_ = 0;

    /**
     * @brief Capability advertised by the peer.
     */
    Role role_ = Role::PUBLISHER;

    /**
     * @brief Owned node label.
     */
    std::string node_;

    /**
     * @brief Number of unread samples addressed to this port.
     */
    std::uint32_t queued_ = 0;

    /**
     * @brief Number of queue references retired or skipped by the overflow policy.
     */
    std::uint64_t dropped_ = 0;
};

}  // namespace XOS::Sme

#endif  // XOS_SME_PEER_H
