/**
 * @file syncer-condition.cc
 * @brief Publishes a single completion event to every waiting thread.
 */

#include "syncer-condition.h"

namespace XOS::TS::Base::Concurrence {

/**
 * @brief Waits for outstanding work to complete.
 */
void SyncerCondition::Wait() {
    std::unique_lock<std::mutex> locker(m_);
    while (!is_completed_) {
        cond_var_.wait(locker);
    }
}

/**
 * @brief Signals completion to threads waiting on this job.
 */
void SyncerCondition::CompletedNotify() {
    std::unique_lock<std::mutex> locker(m_);
    is_completed_ = true;
    cond_var_.notify_all();
}

}
