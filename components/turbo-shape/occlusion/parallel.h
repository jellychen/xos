/**
 * @file parallel.h
 * @brief Synchronous chunk scheduling on the geometry worker pool.
 */

#ifndef TS_OCCLUSION_PARALLEL_H
#define TS_OCCLUSION_PARALLEL_H

#include "../base/parallel/parallel.h"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <latch>
#include <mutex>
#include <type_traits>

namespace XOS::TS::Detail {

/**
 * @brief Allows a first-query build to finish even if every pool worker is a waiting reader.
 * @param workers Participant limit including the calling thread.
 * @param done Completion latch decremented once by each successful participant.
 * @param consume Nonthrowing loop that drains unclaimed chunks and signals its completion.
 * @details Queued callbacks capture no borrowed data. Only workers acquiring a ticket
 * before the caller closes the batch can access the loop. A late callback can safely
 * assist the next batch of the same type or return without touching a retired stack.
 */
template <typename Function>
void RunDeferredJobs(std::size_t workers, std::latch& done, const Function& consume) noexcept {
    /*
     * The gate protects publication and ticket acquisition only. An overlapping
     * build can run on its caller instead of waiting on an unrelated hierarchy.
     */
    static std::mutex      gate;
    static const Function* active     = nullptr;
    static std::size_t     tickets    = 0;
    bool                   registered = false;
    {
        std::lock_guard lock(gate);
        if (!active) {
            active     = &consume;
            tickets    = workers - 1;
            registered = true;
        }
    }
    if (!registered) {
        consume();
        return;
    }
    for (std::size_t worker = 1; worker < workers; ++worker) {
        try {
            Base::SubmitTask([] {
                const Function* run;
                {
                    std::lock_guard lock(gate);
                    if (!tickets) {
                        return;
                    }
                    --tickets;
                    run = active;
                }
                (*run)();
            });
        } catch (...) {
            break;
        }
    }

    /*
     * Revoke unclaimed tickets once the caller drains the counter. Waiting for
     * jobs still queued behind readers of this very tree would deadlock.
     */
    consume();
    {
        std::lock_guard lock(gate);
        if (tickets) {
            done.count_down(tickets);
            tickets = 0;
        }
        active = nullptr;
    }
    done.wait();
}

/**
 * @brief Shares coarse jobs dynamically so slow cores do not hold up a complete range.
 * @tparam Deferred Allow cancellation of workers still queued behind first-query readers.
 * @param count Number of disjoint jobs, indexed from zero.
 * @param parallel Allow workers in threaded builds.
 * @param job Nonthrowing callable borrowed through the final worker barrier.
 * @details The caller participates. Only a pointer to the shared loop enters each queue item.
 */
template <bool Deferred = false, typename Function>
void RunOcclusionJobs(std::size_t count, bool parallel, const Function& job) noexcept {
    static_assert(std::is_nothrow_invocable_v<const Function&, std::size_t>);

    /*
     * Small ranges, worker recursion and serial builds never touch the queue.
     */
    const auto workers = parallel ? std::min<std::size_t>(count, Base::Concurrency()) : 1;
    if (workers < 2) {
        for (std::size_t index = 0; index < count; ++index) {
            job(index);
        }
        return;
    }

    /*
     * The counter only assigns ownership. The latch publishes all disjoint writes.
     */
    std::atomic<std::size_t> next{0};
    std::latch               done(workers);
    const auto               consume = [&]() noexcept {
        for (auto index = next.fetch_add(1, std::memory_order_relaxed); index < count;
             index      = next.fetch_add(1, std::memory_order_relaxed)) {
            job(index);
        }
        done.count_down();
    };

    if constexpr (Deferred) {
        RunDeferredJobs(workers, done, consume);
        return;
    }

    /*
     * If a queue or worker cannot be created, the caller and already submitted
     * workers drain the same counter. Account for every unsubmitted participant.
     */
    for (std::size_t worker = 1; worker < workers; ++worker) {
        try {
            Base::SubmitTask([&consume] { consume(); });
        } catch (...) {
            done.count_down(workers - worker);
            break;
        }
    }
    consume();
    done.wait();
}

}

#endif
