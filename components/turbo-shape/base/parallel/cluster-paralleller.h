/**
 * @file cluster-paralleller.h
 * @brief Single serial or threaded execution slot with FIFO shutdown.
 */

#ifndef TS_BASE_PARALLEL_CLUSTER_PARALLELLER_H
#define TS_BASE_PARALLEL_CLUSTER_PARALLELLER_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "runnable-blocked-queue.h"

namespace XOS::TS::Base::Concurrence {

/**
 * @brief Owns one execution slot and drains accepted tasks on destruction.
 */
class ClusterParalleller final : public XOS::TS::Base::Noncopyable {
protected:

    /**
     * @brief Initializes the cluster paralleller with its default state.
     */
    ClusterParalleller();

public:

    /**
     * @brief Creates a new cluster paralleller.
     * @return Exclusive ownership of the newly allocated result.
     */
    static std::unique_ptr<ClusterParalleller> New();

    /**
     * @brief Closes the queue and joins an attached worker before releasing the slot.
     */
    ~ClusterParalleller();

    /**
     * @brief Submits work to the task queue.
     * @param runnable Work item submitted to the scheduler.
     * @return True if the requested operation succeeds.
     */
    bool Post(const std::function<void()>& runnable);

    /**
     * @brief Closes submissions while allowing pending tasks to finish.
     * @param detach Whether to detach a still-attached worker.
     */
    void MarkExit(bool detach = false);

    /**
     * @brief Closes the slot and finishes ownership of its worker exactly once.
     * @param wait Whether to join the worker unless called from that worker.
     */
    void Exit(bool wait = true);

private:

#ifdef TS_SERIAL
    /**
     * @brief Executes one queue in order and drains it at shutdown.
     */
    struct State {
        /**
         * @brief Flag controlling closed.
         */
        bool closed_ = false;

        /**
         * @brief Flag controlling draining.
         */
        bool draining_ = false;

        /**
         * @brief Pending.
         */
        std::deque<std::function<void()>> pending_;
    };

    /**
     * @brief Shared ownership of the state.
     */
    std::shared_ptr<State> state_ = std::make_shared<State>();
#else
    /**
     * @brief Thread.
     */
    std::thread thread_;
#endif

    /**
     * @brief Shared ownership of the blocked queue.
     */
    std::shared_ptr<RunnableBlockedQueue> blocked_queue_;
};

}

#endif
