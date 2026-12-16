/**
 * @file work-group.cc
 * @brief Share idle time, collection bandwidth and decoded cache space across a volume.
 */

#include "work-group.h"

#include "engine.h"
#include "workspace-catalog.h"

#include <algorithm>

namespace XOS::Strata::Detail {

/**
 * @brief Consume exactly one coalesced wake or return on timeout.
 * @param deadline Earliest due work.
 */
void WorkSignal::Wait(std::chrono::steady_clock::time_point deadline) noexcept {
    if (deadline == std::chrono::steady_clock::time_point::max()) {
        event_.acquire();
    } else if (!event_.try_acquire_until(deadline)) {
        return;
    }
    notified_.exchange(false, std::memory_order_acq_rel);
}

/**
 * @brief Stop only when no live owner or registered engine can post more work.
 */
WorkGroup::~WorkGroup() {
    {
        std::lock_guard lock(mutex_);
        stop_ = true;
    }
    signal_.Notify();
    worker_.Join();
}

/**
 * @brief Lazily create one worker shared by all current and future members.
 * @return Native thread startup result.
 */
int WorkGroup::Start() {
    std::lock_guard lock(mutex_);
    if (started_) {
        return 0;
    }
    const auto error =
        worker_.Start([](void* context) { static_cast<WorkGroup*>(context)->Run(); }, this);
    started_ = !error;
    return error;
}

/**
 * @brief Register an engine after its stream and configuration are valid.
 * @param engine Ready session.
 */
void WorkGroup::Add(Engine& engine) {
    std::lock_guard lock(mutex_);
    members_.push_back(&engine);
    signal_.Notify();
}

/**
 * @brief Unpublish before waiting so that a busy volume cannot starve detach.
 * @param engine Sole departing session.
 */
void WorkGroup::Remove(Engine& engine) {
    std::unique_lock lock(mutex_);
    std::erase(members_, &engine);
    signal_.Notify();
    idle_.wait(lock, [&] { return visiting_ != &engine; });
    Return(engine);
}

/**
 * @brief Change the limit between physical opens. Closed handles hold no grants.
 * @param bytes Decoded byte budget.
 */
void WorkGroup::Reset(std::int64_t bytes) noexcept {
#ifdef STRATA_NO_CACHE
    bytes = 0;
#endif
    configured_ = bytes;
    pressure_.store(false, std::memory_order_relaxed);
    const auto initial = Options::CacheBudget(0, configured_);
    limit_.store(initial, std::memory_order_relaxed);
    share_.store(initial, std::memory_order_relaxed);
}

/**
 * @brief Publish a new volume tier without taking any workspace lock.
 * @param size Committed physical stream boundary in bytes.
 */
void WorkGroup::Resize(std::int64_t size) noexcept {
    const auto limit = Options::CacheBudget(size, configured_);
    if (limit == Budget()) {
        return;
    }

    /*
     * Claims can race with a downward transition. Pair this publication and
     * reservation check with the post-claim check in Claim. At least one side
     * observes the other, even when the worker is asleep.
     */
    limit_.store(limit);
    share_.store(limit, std::memory_order_relaxed);
    if (reserved_.load() > limit) {
        pressure_.store(true, std::memory_order_release);
        signal_.Notify();
    }
}

/**
 * @brief Claim whole MiB increments on misses, preserving a per-workspace upper bound.
 * @param engine Locked workspace.
 * @param need Requested total bytes.
 * @return Granted bytes, possibly smaller under pressure.
 */
Number WorkGroup::Claim(Engine& engine, Number need) noexcept {
    const Number limit  = limit_.load(std::memory_order_relaxed);
    const Number cap    = Options::CacheCeiling(engine.options_.cache_bytes_, limit);
    const Number target = std::min(cap, need);
    if (target <= engine.grant_) {
        return engine.grant_;
    }

    constexpr Number quantum = 1 << 20;
    const auto want = std::min(cap - engine.grant_, std::max(quantum, target - engine.grant_));
    auto       used = reserved_.load(std::memory_order_relaxed);
    while (used < limit) {
        const auto delta = std::min(want, limit - used);
        if (reserved_.compare_exchange_weak(used, used + delta)) {
            if (used + delta > limit_.load()) {
                reserved_.fetch_sub(delta, std::memory_order_relaxed);
                break;
            }
            engine.grant_ += delta;
            break;
        }
    }
    if (engine.grant_ < target && engine.grant_ < share_.load(std::memory_order_relaxed) &&
        !pressure_.exchange(true, std::memory_order_relaxed)) {
        signal_.Notify();
    }
    return engine.grant_;
}

/**
 * @brief Return a closed workspace's allowance exactly once.
 * @param engine Workspace excluded from concurrent grant requests.
 */
void WorkGroup::Return(Engine& engine) noexcept {
    reserved_.fetch_sub(engine.grant_, std::memory_order_relaxed);
    share_.store(limit_.load(std::memory_order_relaxed), std::memory_order_relaxed);
    engine.grant_ = 0;
}

/**
 * @brief Process one step per member, skipping workspaces held by foreground operations.
 */
void WorkGroup::Run() {
    using Clock                = std::chrono::steady_clock;
    auto             directory = Clock::now() + std::chrono::seconds(60);
    std::unique_lock registry(mutex_);
    while (!stop_) {
        auto       deadline = Clock::time_point::max();
        const bool pressure =
            pressure_.exchange(false, std::memory_order_acquire) || Reserved() > Budget();
        Number count = 0;
        if (pressure) {
            for (auto* member : members_) {
                count += member->exit_.load(std::memory_order_acquire) == ExitState::RUNNING;
            }
        }
        const auto share = limit_.load(std::memory_order_relaxed) / std::max<Number>(1, count);
        if (pressure) {
            share_.store(share, std::memory_order_relaxed);
        }
        const auto size = members_.size();
        for (std::size_t i = 0; i < size && i < members_.size() && !stop_; ++i) {
            auto& engine = *members_[i];
            if (engine.exit_.load(std::memory_order_acquire) == ExitState::CLOSED) {
                continue;
            }
            visiting_ = &engine;
            registry.unlock();
            {
                std::unique_lock lock(engine.mutex_, std::try_to_lock);
                if (!lock) {
                    deadline = std::min(deadline, Clock::now() + std::chrono::milliseconds(1));
                } else {
                    if (pressure && engine.grant_ > share) {
                        const auto released = engine.ReduceCache(share);
                        reserved_.fetch_sub(released, std::memory_order_relaxed);
                    }
                    if (engine.buffered_.started_.load(std::memory_order_acquire)) {
                        deadline = std::min(deadline, engine.Service(lock));
                    }
                }
            }
            registry.lock();
            visiting_ = nullptr;
            idle_.notify_all();
        }
        /*
         * Never enter the directory while holding the membership mutex. One
         * worker handles both timers and explicit requests in serialized turns.
         */
        if (!stop_ && (pending_.load(std::memory_order_acquire) || Clock::now() >= directory)) {
            registry.unlock();
            directory = owner_.Service();
            registry.lock();
        }
        /*
         * A dirty or busy member keeps its entire grant until safe. Retry
         * without forcing an early commit or spinning while timers are disabled.
         */
        if (Reserved() > Budget()) {
            deadline = std::min(deadline, Clock::now() + std::chrono::milliseconds(50));
        }
        deadline = std::min(deadline, directory);
        if (!stop_ && deadline > Clock::now()) {
            registry.unlock();
            signal_.Wait(deadline);
            registry.lock();
        }
    }
}

}
