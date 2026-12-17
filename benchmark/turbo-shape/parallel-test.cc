/**
 * @file parallel-test.cc
 * @brief Exercises queue shutdown, nested scheduling and completion in both worker modes.
 */

#include <base/parallel/cluster.h>
#include <base/parallel/parallel.h>
#include <base/parallel/counted-semaphore.h>
#include <base/parallel/counted-waitable.h>
#include <base/parallel/ref-count.h>
#include <base/parallel/runnable-blocked-queue-mutil-consumers.h>
#include <base/parallel/runnable-group.h>
#include <base/parallel/spinlocker-lock-guard.h>
#include <base/parallel/syncer-condition.h>
#include <base/parallel/thread-fence.h>

#include <atomic>
#include <stdexcept>
#include <thread>
#include <vector>

namespace {
using namespace XOS::TS::Base::Concurrence;

/**
 * @brief Checks a scheduling contract in release builds.
 * @param valid Result of the observed operation or state.
 * @throws std::runtime_error When an invariant fails.
 */
void Check(bool valid) {
    if (!valid) {
        throw std::runtime_error("Parallel execution contract violated");
    }
}

/**
 * @brief Verifies the compile-time worker policy even when the loop explicitly requests splitting.
 */
void CheckWorkerPolicy() {
    using namespace XOS::TS::Base;
    const auto          caller    = std::this_thread::get_id();
    std::atomic<size_t> remote    = 0;
    std::atomic<size_t> completed = 0;
    ParallelFor(4096, 1, [&](size_t) {
        if (std::this_thread::get_id() != caller) {
            ++remote;
        }
        ++completed;
    });
    Check(completed == 4096);
#ifdef TS_SERIAL
#if defined(TS_HAS_BASE) && !defined(EIGEN_DONT_PARALLELIZE)
#error Serial kernel targets must disable Eigen workers
#endif
    Check(Concurrency() == 1 && remote == 0);
#else
    Check(Concurrency() == 1 || remote > 0);
#endif
}

/**
 * @brief Closes a queue while an accepted callback is submitting its successor.
 */
void CheckDrain() {
    RunnableBlockedQueue queue;
    int                  finished = 0;
    Check(queue.Post([&] {
        ++finished;
        Check(queue.Post([&] { ++finished; }));
        queue.Close();
    }));
    while (queue.Drained()) {
    }
    Check(finished == 2 && !queue.Post([] {}) && !queue.Drained());

    /*
     * The last producer may close a consumer pool before it has started.
     * Every previously accepted item must still execute exactly once.
     */
    RunnableBlockedQueueMutilConsumers shared;
    std::atomic<unsigned>              total = 0;
    for (unsigned i = 0; i < 1024; ++i) {
        Check(shared.Post([&] { ++total; }));
    }
    shared.Close();
    const auto drain = [&] {
        while (shared.WaitAndRun()) {
        }
    };
#ifdef TS_SERIAL
    drain();
#else
    {
        std::vector<std::jthread> workers;
        for (int i = 0; i < 4; ++i) {
            workers.emplace_back(drain);
        }
    }
#endif
    Check(total == 1024);
    bool rejected = false;
    try {
        shared.Post([] {});
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    Check(rejected);
}

/**
 * @brief Verifies FIFO order, automatic joins, explicit exit and repeat shutdown.
 */
void CheckCluster() {
    std::vector<unsigned> order;
    {
        ThreadCluster workers(2);
#ifdef TS_SERIAL
        Check(workers.ThreadsCount() == 1);
#else
        Check(workers.ThreadsCount() == 2);
#endif
        Check(!workers.Run(-1, [] {}) && !workers.Run(0, {}));
        for (unsigned i = 0; i < 1024; ++i) {
            Check(workers.Run(0, [&, i] { order.push_back(i); }));
        }
    }
    Check(order.size() == 1024);
    for (unsigned i = 0; i < order.size(); ++i) {
        Check(order[i] == i);
    }

    ThreadCluster workers(2);
    Check(workers.Exit(true) && workers.Exit(true) && !workers.Run(0, [] {}));
}

/**
 * @brief Verifies nested batches, exception propagation and reusing a completed group.
 */
void CheckGroups() {
    RunnableGroup group;
    Spinlocker    lock;
    unsigned      sum = 0;
    for (unsigned i = 0; i < 256; ++i) {
        Check(group.Run([&] {
            RunnableGroup nested;
            Check(nested.Run([&] {
                SpinlockerLockGuard guard(lock);
                ++sum;
            }));
            nested.Wait();
        }));
    }
    Check(group.Run([] { throw std::invalid_argument("worker failure"); }));
    bool caught = false;
    try {
        group.Wait();
    } catch (const std::invalid_argument&) {
        caught = true;
    }
    Check(caught && sum == 256);
    Check(group.Run([&] { ++sum; }));
    group.Wait();
    Check(sum == 257);
}

/**
 * @brief Verifies multi-waiter notifications, zero initial permits and reference transitions.
 */
void CheckSignals() {
    CountedSemaphore      permits(0);
    CountedWaitable       ready(4);
    SyncerCondition       finished;
    std::atomic<unsigned> resumed = 0;
    const auto            wait    = [&] {
        permits.Wait();
        ready.Wait();
        finished.Wait();
        ++resumed;
    };
#ifndef TS_SERIAL
    std::vector<std::jthread> consumers;
    for (int i = 0; i < 4; ++i) {
        consumers.emplace_back(wait);
    }
#endif
    for (int i = 0; i < 4; ++i) {
        permits.Signal();
        ready.Signal();
    }
    ready.Signal();
    finished.CompletedNotify();
#ifdef TS_SERIAL
    for (int i = 0; i < 4; ++i) {
        wait();
    }
#else
    consumers.clear();
#endif
    Check(resumed == 4);

    RefCountAtomic owners(1);
    ThreadFence::Store();
    Check(owners.Increment() == 1 && owners.Decrement() && owners.IsOne());
    ThreadFence::Load();
    Check(!owners.Decrement() && owners.IsZero());
}
}

/**
 * @brief Runs all worker and synchronization regressions.
 * @return Zero if every accepted task completed with the expected state.
 */
int main() {
    CheckWorkerPolicy();
    CheckDrain();
    CheckCluster();
    CheckGroups();
    CheckSignals();
    return 0;
}
