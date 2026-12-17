/**
 * @file runnable-group.h
 * @brief Batches nested jobs using the kernel worker pool.
 */

#ifndef TS_BASE_PARALLEL_RUNNABLE_GROUP_H
#define TS_BASE_PARALLEL_RUNNABLE_GROUP_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "parallel.h"

namespace XOS::TS::Base::Concurrence {

/**
 * @brief Owns a reusable batch of tasks submitted to the bounded worker pool.
 */
class RunnableGroup final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Initializes the runnable group with its default state.
     */
    RunnableGroup();

    /**
     * @brief Executes the requested operation.
     * @param runnable Work item submitted to the scheduler.
     * @return True on success, false if the input or operation is invalid.
     */
    bool Run(const std::function<void()>& runnable);

    /**
     * @brief Waits for outstanding work to complete.
     */
    void Wait();

private:

    /**
     * @brief Waits for accepted work on destruction and records the first task exception.
     */
    TaskGroup group_;
};

}

#endif
