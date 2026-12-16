/**
 * @file member.h
 * @brief Track one process-independent port identity under the service guard.
 */

#ifndef XOS_SME_MEMBER_H
#define XOS_SME_MEMBER_H

#include "types.h"

namespace XOS::Sme::Detail {

/**
 * @brief Track one process-independent port identity under the service guard.
 */
struct Member {
    /**
     * @brief Generation, zero while detached.
     */
    std::uint64_t id_;

    /**
     * @brief Cumulative overflow count.
     */
    std::uint64_t dropped_;

    /**
     * @brief Delivery capability.
     */
    Role role_;

    /**
     * @brief Number of pending slot bits for this member.
     */
    std::uint32_t queued_;

    /**
     * @brief Number of outstanding read leases.
     */
    std::uint32_t borrowed_;

    /**
     * @brief Number of outstanding exclusive writes.
     */
    std::uint32_t loans_;

    /**
     * @brief Terminated discovery label.
     */
    char node_[64];

    /**
     * @brief Sleep registrations to discard on abrupt exit.
     */
    std::uint32_t waiting_;

    /**
     * @brief First unread position in the circular queue of slot indices.
     */
    std::uint32_t head_;

    /**
     * @brief One byte per slot. The pending bitmap is authoritative during recovery.
     */
    std::uint8_t queue_[kMaxSlots];
};

}  // namespace XOS::Sme::Detail

#endif  // XOS_SME_MEMBER_H
