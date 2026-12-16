/**
 * @file work-group.h
 * @brief One scheduler and one decoded-content allowance per physical volume.
 */

#ifndef STRATA_FS_WORK_GROUP_H
#define STRATA_FS_WORK_GROUP_H

#include "options.h"
#include "metadata/page-budget.h"
#include "../platform/worker.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <semaphore>
#include <vector>

namespace XOS::Strata::Detail {

class Engine;
class WorkspaceCatalog;

/**
 * @brief Remember a wake between inspecting deadlines and falling asleep.
 */
struct WorkSignal {
    std::binary_semaphore event_{0};
    std::atomic<bool>     notified_{false};

    /**
     * @brief Coalesce dirty, collection and shutdown notifications.
     */
    void Notify() noexcept {
        if (!notified_.exchange(true, std::memory_order_acq_rel)) {
            event_.release();
        }
    }

    /**
     * @brief Sleep until a notification or the earliest published deadline.
     * @param deadline Absolute monotonic time or the maximum value to park indefinitely.
     */
    void Wait(std::chrono::steady_clock::time_point deadline) noexcept;
};

/**
 * @brief Round-robin maintenance across independent pagers without nested engine locks.
 */
class WorkGroup {
public:

    /**
     * @brief Bind the scheduler to its enclosing directory.
     * @param owner Directory kept alive through worker shutdown.
     */
    explicit WorkGroup(WorkspaceCatalog& owner) noexcept : owner_(owner) {
    }

    /**
     * @brief Stop the scheduler after the last engine detaches.
     */
    ~WorkGroup();

    /**
     * @brief Start the volume worker before publishing a new engine.
     * @return Zero on success, otherwise a positive thread creation error.
     */
    int Start();

    /**
     * @brief Publish a fully initialized engine to the scheduler.
     * @param engine Member kept alive until Remove returns.
     */
    void Add(Engine& engine);

    /**
     * @brief Wait for an in-flight visit and exclude the engine from future scans.
     * @param engine Departing member.
     */
    void Remove(Engine& engine);

    /**
     * @brief Set the cache ceiling while the physical file is closed.
     * @param bytes Maximum aggregate decoded content.
     */
    void Reset(std::int64_t bytes) noexcept;

    /**
     * @brief Adjust the ceiling only after a successful outer publication or recovery.
     * @param size Minimum host length containing both committed streams.
     */
    void Resize(std::int64_t size) noexcept;

    /**
     * @brief Query the current volume-wide tier independently of grants in use.
     * @return Decoded content ceiling in bytes.
     */
    [[nodiscard]] std::int64_t Budget() const noexcept {
        return limit_.load(std::memory_order_relaxed);
    }

    /**
     * @brief Increase one member's grant in amortized chunks up to the shared ceiling.
     * @param engine Locked requesting engine.
     * @param need Desired byte capacity including existing images.
     * @return New effective ceiling for this engine.
     */
    std::int64_t Claim(Engine& engine, std::int64_t need) noexcept;

    /**
     * @brief Relinquish a grant on close even if the developer keeps the handle.
     * @param engine Locked departing engine.
     */
    void Return(Engine& engine) noexcept;

    /**
     * @brief Report the sum of outstanding cache grants.
     * @return Logical cache allowance in use, in bytes.
     */
    std::int64_t Reserved() const noexcept {
        return reserved_.load(std::memory_order_relaxed);
    }

    /**
     * @brief A manual directory slice is pending on the same thread as child maintenance.
     */
    std::atomic<bool> pending_{false};
    WorkSignal        signal_;

    /**
     * @brief Directory and workspace LOG pagers draw from the same physical allowance.
     */
    Metadata::PageBudget pages_;

private:

    /**
     * @brief Visit each runnable engine once before sleeping or starting another round.
     */
    void Run();

    /**
     * @brief Registry protection never extends into pager I/O or a blocking engine lock.
     */
    WorkspaceCatalog&       owner_;
    std::mutex              mutex_;
    std::condition_variable idle_;
    std::vector<Engine*>    members_;
    Engine*                 visiting_ = nullptr;
    Platform::Worker        worker_;
    bool                    started_ = false, stop_ = false;

    /**
     * @brief Claims use atomic accounting without a global lock on cache hits.
     */
    std::int64_t              configured_ = 0;
    std::atomic<std::int64_t> reserved_{0};
    std::atomic<std::int64_t> limit_{0};
    std::atomic<std::int64_t> share_{0};
    std::atomic<bool>         pressure_{false};
};

}

#endif
