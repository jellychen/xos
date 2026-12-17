/**
 * @file cluster.h
 * @brief Owns explicitly addressed execution slots with FIFO processing.
 */

#ifndef TS_BASE_PARALLEL_CLUSTER_H
#define TS_BASE_PARALLEL_CLUSTER_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "cluster-paralleller.h"

namespace XOS::TS::Base::Concurrence {

/**
 * @brief Owns FIFO execution slots and joins them before releasing their queues.
 */
class ThreadCluster final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Initializes the thread cluster from the supplied parameters.
     * @param count Requested slots, zero for hardware concurrency and one in serial builds.
     */
    ThreadCluster(size_t count = 0);

    /**
     * @brief Drains all attached workers before their queues go out of scope.
     */
    ~ThreadCluster();

    /**
     * @brief Retrieves the default of the thread cluster.
     * @return Borrowed default reference, valid while the underlying storage is unchanged.
     */
    static ThreadCluster& Default();

    /**
     * @brief Reports the number of threads.
     * @return Number of threads in the active range.
     */
    size_t ThreadsCount() const;

    /**
     * @brief Executes the requested operation.
     * @param slot Zero-based execution slot.
     * @param runnable Work item submitted to the scheduler.
     * @return True on success, false if the input or operation is invalid.
     */
    bool Run(int slot, const std::function<void()>& runnable);

    /**
     * @brief Stops submissions to every slot before releasing any worker.
     * @param wait Whether to join workers instead of detaching them.
     * @return True if the requested operation succeeds.
     */
    bool Exit(bool wait = false);

private:

    /**
     * @brief Number of thread entries.
     */
    size_t thread_count_ = 0;

    /**
     * @brief Owned threads storage.
     */
    std::vector<std::unique_ptr<ClusterParalleller>> threads_;
};

}

#endif
