/**
 * @file completion.h
 * @brief Tracks one operation and the results of any parallel seed attempts.
 */

#ifndef XOS_MEMBERLIST_COMPLETION_H
#define XOS_MEMBERLIST_COMPLETION_H

#include "backend-types.h"
#include "result.h"

#include <future>

namespace XOS::Memberlist::Detail {

/**
 * @brief Tracks one operation and the results of any parallel seed attempts.
 */
struct Completion {
    /**
     * @brief Receives the final result from the polling thread.
     */
    std::promise<Result> promise_;

    /**
     * @brief Final deadline and count of unfinished seed attempts.
     */
    Clock::time_point deadline_;
    std::size_t       remaining_ = 1;

    /**
     * @brief Count of successful seed exchanges and the last failure.
     */
    Result result_;

    /**
     * @brief Prevents completion on a later retransmission after a timeout or shutdown.
     */
    bool finished_ = false;
};

}

#endif
