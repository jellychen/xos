/**
 * @file pending-stream.h
 * @brief Assembles a stream message and tracks its completion.
 */

#ifndef XOS_MEMBERLIST_PENDING_STREAM_H
#define XOS_MEMBERLIST_PENDING_STREAM_H

#include "completion.h"

#include <memory>

namespace XOS::Memberlist::Detail {

/**
 * @brief Assembles a stream message and tracks its completion.
 */
struct PendingStream {
    /**
     * @brief Bytes available so far and expiration if the message remains incomplete.
     */
    Bytes             bytes_;
    Clock::time_point deadline_;

    /**
     * @brief Completion for joins and user writes, if any.
     */
    std::shared_ptr<Completion> completion_;

    /**
     * @brief Sequence verifier for TCP pings.
     */
    std::uint32_t sequence_ = 0;

    /**
     * @brief Distinguishes local request, reliable write and join exchanges.
     */
    bool outbound_ = false;
    bool user_     = false;
    bool join_     = false;
};

}

#endif
