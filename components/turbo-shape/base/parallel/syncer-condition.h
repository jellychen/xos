/**
 * @file syncer-condition.h
 * @brief Publishes a single completion event to every waiting thread.
 */

#ifndef TS_BASE_PARALLEL_SYNCER_CONDITION_H
#define TS_BASE_PARALLEL_SYNCER_CONDITION_H

#include "base/require.h"
#include "base/containers/noncopyable.h"

namespace XOS::TS::Base::Concurrence {

/**
 * @brief Publishes a single completion event to every waiting thread.
 */
class SyncerCondition final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Initializes the syncer condition with its default state.
     */
    SyncerCondition() = default;

    /**
     * @brief Waits for outstanding work to complete.
     */
    void Wait();

    /**
     * @brief Signals completion to threads waiting on this job.
     */
    void CompletedNotify();

protected:

    /**
     * @brief Whether this element is completed.
     */
    bool is_completed_ = false;

    /**
     * @brief Component M.
     */
    mutable std::mutex m_;

    /**
     * @brief Cond var.
     */
    std::condition_variable cond_var_;
};

}

#endif
