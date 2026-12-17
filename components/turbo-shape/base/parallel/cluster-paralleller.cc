/**
 * @file cluster-paralleller.cc
 * @brief Executes one queue in order and drains it at shutdown.
 */

#include "cluster-paralleller.h"

namespace XOS::TS::Base::Concurrence {

/**
 * @brief Initializes the cluster paralleller with its default state.
 */
ClusterParalleller::ClusterParalleller() {
#ifndef TS_SERIAL
    blocked_queue_ = std::make_shared<RunnableBlockedQueue>();
    thread_        = std::thread([queue(blocked_queue_)]() {
        while (queue->Drained()) {
        }
    });
#endif
}

/**
 * @brief Creates a new cluster paralleller.
 * @return Exclusive ownership of the newly allocated result.
 */
std::unique_ptr<ClusterParalleller> ClusterParalleller::New() {
    return std::unique_ptr<ClusterParalleller>(new ClusterParalleller());
}

/**
 * @brief Submits work to the task queue.
 * @param runnable Work item submitted to the scheduler.
 * @return True if the requested operation succeeds.
 */
bool ClusterParalleller::Post(const std::function<void()>& runnable) {
    if (!runnable) {
        return false;
    }
#ifdef TS_SERIAL
    /*
     * Keep queued work alive if a callback releases the dispatcher itself.
     */
    auto state = state_;
    if (state->closed_) {
        return false;
    }
    state->pending_.push_back(runnable);
    if (!state->draining_) {
        state->draining_ = true;
        try {
            while (!state->pending_.empty()) {
                auto task = std::move(state->pending_.front());
                state->pending_.pop_front();
                task();
            }
        } catch (...) {
            state->draining_ = false;
            state->pending_.clear();
            throw;
        }
        state->draining_ = false;
    }
    return true;
#else
    return blocked_queue_->Post(runnable);
#endif
}

/**
 * @brief Closes submissions while allowing pending tasks to finish.
 * @param detach Whether to detach a still-attached worker.
 */
void ClusterParalleller::MarkExit(bool detach) {
#ifdef TS_SERIAL
    state_->closed_ = true;
#else
    blocked_queue_->Close();
    if (detach && thread_.joinable()) {
        thread_.detach();
    }
#endif
}

/**
 * @brief Closes the slot and finishes ownership of its worker exactly once.
 * @param wait Whether to join the worker unless called from that worker.
 */
void ClusterParalleller::Exit(bool wait) {
#ifdef TS_SERIAL
    state_->closed_ = true;
#else
    blocked_queue_->Close();
    if (!thread_.joinable()) {
        return;
    }
    if (wait && thread_.get_id() != std::this_thread::get_id()) {
        thread_.join();
    } else {
        thread_.detach();
    }
#endif
}

/**
 * @brief Finishes accepted work even if the owner omitted an explicit exit.
 */
ClusterParalleller::~ClusterParalleller() {
    Exit(true);
}

}
