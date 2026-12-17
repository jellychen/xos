/**
 * @file runnable-group.cc
 * @brief Uses the shared worker pool and inline nested execution for independent batches.
 */

#include "runnable-group.h"

namespace XOS::TS::Base::Concurrence {

/**
 * @brief Starts an empty batch without allocating another thread cluster.
 */
RunnableGroup::RunnableGroup() = default;

/**
 * @brief Schedules a task and joins inline when called inside a worker.
 * @param runnable Callback whose borrowed objects must remain valid through Wait.
 * @return False for an empty task.
 */
bool RunnableGroup::Run(const std::function<void()>& runnable) {
    if (!runnable) {
        return false;
    }
    group_.Run(runnable);
    return true;
}

/**
 * @brief Waits for this batch only, then propagates its first task exception.
 */
void RunnableGroup::Wait() {
    group_.Wait();
}

}
