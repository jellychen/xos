/**
 * @file mark-team.h
 * @brief Persistent helpers for a heap's parallel trace phases.
 */

#ifndef COMPONENTS_MEMORA_MARK_TEAM_H
#define COMPONENTS_MEMORA_MARK_TEAM_H

#include "parallel-marker.h"

#if !MEMORA_SINGLE_THREAD
namespace XOS::Memora::Detail {

/**
 * @brief Lazily starts helpers and joins every participating worker before mark termination.
 */
class MarkTeam final {
public:

    /**
     * @brief Configures one team per heap without starting any helpers.
     * @param queue Shared page queue.
     * @param mutex Lock serializing queue changes and phase transitions.
     * @param workers Requested total marker count, zero selects the automatic policy.
     */
    MarkTeam(Marker& queue, Mutex& mutex, std::size_t workers) noexcept;

    /**
     * @brief Stops idle workers after the owning coordinator has exited.
     */
    ~MarkTeam();

    /**
     * @brief Checks whether there is sufficient independent work for multiple workers.
     * @param nextProbe Minimum queue size for another sample within this cycle.
     * @return True if a parallel phase can amortize waking the helpers.
     */
    [[nodiscard]] bool Ready(std::size_t& nextProbe) const noexcept {
        /*
         * Explicit worker counts retain their lower activation threshold.
         */
        const auto pages = queue_.QueuedPages();
        if (!limit_ || pages < (automatic_ ? 64u : 8u) || pages < nextProbe) {
            return false;
        }
        if (!automatic_ || queue_.HasParallelWork()) {
            return true;
        }

        /*
         * A shrinking sparse queue should pay the sampling cost only once per cycle.
         */
        nextProbe = pages * 2;
        return false;
    }

    /**
     * @brief Runs a parallel phase with the coordinator participating until all private work
     * drains.
     * @return Number of blocks scanned by helpers, excluding the coordinator.
     */
    std::size_t Trace() noexcept;

private:

    /**
     * @brief Shared queue and its synchronization domain, both owned by the containing heap.
     */
    Marker& queue_;
    Mutex&  mutex_;

    /**
     * @brief Keep the default pool small enough to leave CPU time for concurrent mutators.
     */
    static constexpr std::size_t          max_helpers_ = 3;
    std::array<std::thread, max_helpers_> helpers_;

    /**
     * @brief Reserve an initial word per helper before the coordinator starts draining.
     */
    std::array<MarkBlock, max_helpers_> initial_;

    /**
     * @brief Maximum helper count, automatic activation policy and current pool size.
     */
    std::size_t limit_;
    const bool  automatic_;
    std::size_t count_ = 0;

    /**
     * @brief Epoch and completion predicates use the same lock as the page queue.
     */
    std::condition_variable wake_;
    std::condition_variable complete_;
    std::uint64_t           epoch_     = 0;
    std::size_t             remaining_ = 0;
    std::size_t             blocks_    = 0;
    bool                    shutdown_  = false;

    /**
     * @brief Waits on generations so a delayed worker cannot miss its first phase.
     * @param index Stable worker slot for its first block.
     */
    void Run(std::size_t index) noexcept;
};
}
#endif

#endif
