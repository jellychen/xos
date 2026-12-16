/**
 * @file message.h
 * @brief Describe a committed sample without process-local addresses.
 */

#ifndef XOS_SME_MESSAGE_H
#define XOS_SME_MESSAGE_H

#include "types.h"

namespace XOS::Sme {

/**
 * @brief Describe a committed sample without process-local addresses.
 */
struct Message {
    /**
     * @brief Monotonic service sequence, also the correlation ID of a request.
     */
    std::uint64_t sequence_ = 0;

    /**
     * @brief Originating port generation.
     */
    std::uint64_t source_ = 0;

    /**
     * @brief Original request sequence on replies, zero for all other messages.
     */
    std::uint64_t request_ = 0;

    /**
     * @brief Application tag, event ID or blackboard key.
     */
    std::uint64_t key_ = 0;

    /**
     * @brief Number of valid bytes in the payload.
     */
    std::uint64_t size_ = 0;
};

}  // namespace XOS::Sme

#endif  // XOS_SME_MESSAGE_H
