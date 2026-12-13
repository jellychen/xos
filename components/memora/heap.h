/**
 * @file heap.h
 * @brief Shared heap lifecycle and collector coordination.
 */

#ifndef COMPONENTS_MEMORA_HEAP_H
#define COMPONENTS_MEMORA_HEAP_H

#include "marker.h"
#include "mark-team.h"
#include "platform.h"
#include "root.h"
#include "statistics.h"

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace XOS::Memora {

class Thread;
template <typename T, bool WeakReference>
class Handle;

/**
 * @brief Owns all spans and one collector. Destroy handles and thread contexts first.
 */
class Heap final {
public:

    /**
     * @brief Starts an empty heap with a soft trigger and an optional span budget.
     * @param minimumBytes Minimum allocation pressure before an automatic cycle.
     * @param limitBytes Hard span byte limit, or zero for unlimited.
     * @param markWorkers Total markers, zero for automatic selection, one for serial tracing.
     * @throws std::system_error if the hosted worker cannot start.
     */
    explicit Heap(
        std::size_t minimumBytes = 4 * 1024 * 1024,
        std::size_t limitBytes   = 0,
        std::size_t markWorkers  = 0);

    /**
     * @brief Finishes pending work and frees all storage. Outstanding users are fatal.
     */
    ~Heap();

    /**
     * @brief Returns the shared heap used by default thread attachments.
     * @return Heap owned by this runtime until static destruction.
     * @throws std::system_error if the first worker cannot start.
     */
    static Heap& Default();

    /**
     * @brief Prevents splitting the registry.
     * @param other Existing heap.
     */
    Heap(const Heap& other) = delete;

    /**
     * @brief Prevents changing the heap of a thread.
     * @param other Existing heap.
     * @return Unavailable.
     */
    Heap& operator=(const Heap& other) = delete;

    /**
     * @brief Reads the most recently published counters.
     * @return Independent value snapshot.
     */
    [[nodiscard]] Statistics Stats() const noexcept;

    /**
     * @brief Schedules a fresh snapshot from managed or unmanaged code. In single-thread mode the
     * next Poll services it.
     */
    void RequestCollection() noexcept;

private:

    friend class Thread;
    template <typename T, bool WeakReference>
    friend class Handle;

    /**
     * @brief Synchronizes registration, root handoff, span exchange and collection requests.
     */
    mutable Detail::Mutex gate_;

    /**
     * @brief Serializes brief units of tracing with deletion log flushes.
     */
    Detail::Mutex trace_;

    /**
     * @brief Isolate the frequently polled flags from mutex and registry writes on 128-byte lines.
     */
    alignas(128) std::atomic<bool> stopping_{false};

    /**
     * @brief Changes only while every registered thread is quiescent.
     */
    bool marking_ = false;

    /**
     * @brief Keep registry writes on a separate line from the stop flag and count active users.
     */
    alignas(128) Thread* threads_ = nullptr;
    std::size_t running_          = 0;

    /**
     * @brief Sentinel lists for cross-thread strong and weak references.
     */
    Detail::Root strong_;
    Detail::Root weak_;

    /**
     * @brief All active spans and the subset available for exclusive allocation.
     */
    Detail::Span* pages_ = nullptr;
    Detail::Span* ready_ = nullptr;

    /**
     * @brief Page work stack, used only while tracing.
     */
    Detail::Marker marker_;

    /**
     * @brief Growth policy and accounting for span allocations.
     */
    const std::size_t minimum_;
    const std::size_t limit_;
    Statistics        stats_;

    /**
     * @brief Bytes charged to mutators since the last snapshot and next pressure threshold.
     */
    std::size_t growth_  = 0;
    std::size_t trigger_ = 0;

    /**
     * @brief Window for the last active allocator population, separate from live-set growth.
     */
    std::size_t parallel_window_ = 0;

    /**
     * @brief Coalesced manual or automatic request, protected by the gate on threaded hosts.
     */
    bool requested_ = false;

    /**
     * @brief An explicit request also trims the empty-page cache.
     */
    bool trim_ = false;

#if !MEMORA_SINGLE_THREAD

    /**
     * @brief Only the idle coordinator waits for work or shutdown.
     */
    std::condition_variable work_ready_;

    /**
     * @brief The current collector waits for the last active participant.
     */
    std::condition_variable quiescent_;

    /**
     * @brief Parked participants wait for the end of the current pause.
     */
    std::condition_variable resumed_;

    /**
     * @brief Explicit collectors and throttled allocators wait for a completed epoch.
     */
    std::condition_variable completed_;

    /**
     * @brief Signals worker shutdown after the last registered participant exits.
     */
    bool shutdown_ = false;

    /**
     * @brief Number of cycles claimed by the coordinator or a synchronous caller, including
     * in-flight work.
     */
    std::uint64_t started_ = 0;

    /**
     * @brief Persistent helper pool. The coordinator joins before its destructor runs.
     */
    Detail::MarkTeam team_;

    /**
     * @brief Published only after the entire phase completes.
     */
    std::size_t helper_blocks_ = 0;

    /**
     * @brief Last member so every worker dependency has already been initialized.
     */
    std::thread worker_;

    /**
     * @brief Runs requested cycles until shutdown.
     */
    void Run() noexcept;

    /**
     * @brief Queues at most one additional snapshot under the registry lock.
     */
    void Schedule() noexcept;

    /**
     * @brief Claims and publishes an exclusive cycle while releasing the gate during tracing.
     * @param lock Held registry lock, reacquired before returning.
     */
    void RunCycle(std::unique_lock<Detail::Mutex>& lock) noexcept;
#endif

    /**
     * @brief Transfers a page to an attached allocator.
     * @param thread Active requester that can park under allocation pressure.
     * @param layout Required object layout.
     * @return Exclusive span or null when the budget or allocator refuses.
     */
    Detail::Span* Acquire(Thread& thread, const Detail::Layout& layout) noexcept;

    /**
     * @brief Returns a partial page under the registry lock.
     * @param span Detached page, possibly null.
     */
    void Release(Detail::Span* span) noexcept;

    /**
     * @brief Freezes the caller and requests a fresh snapshot in one critical section.
     * @param thread Active participant restored after the requested sweep.
     * @param trim Release every empty page for manual or allocation-failure requests.
     */
    void Collect(Thread& thread, bool trim = true) noexcept;

    /**
     * @brief Executes one complete epoch, including concurrent sweeping.
     * @param recycle True for automatic cycles with a reusable page budget.
     */
    void Cycle(bool recycle) noexcept;

    /**
     * @brief Freezes root lists, starts or terminates tracing and resumes mutators.
     * @param snapshot Spans isolated at the initial handshake.
     * @param begin True for the initial snapshot.
     */
    void Pause(Detail::Span*& snapshot, bool begin) noexcept;

    /**
     * @brief Recycles dead slots and returns surplus empty spans to the host.
     * @param snapshot Detached ownership chain.
     * @param recycle True when ordinary empty spans may be kept until the next cycle.
     */
    void Sweep(Detail::Span* snapshot, bool recycle) noexcept;

    /**
     * @brief Charges a newly leased span and schedules a cycle at the growth threshold.
     * @param bytes Storage and metadata bytes under the heap gate.
     */
    void Charge(std::size_t bytes) noexcept;

#if !MEMORA_SINGLE_THREAD

    /**
     * @brief Drains a thread's SATB records with trace ownership.
     * @param thread Quiescent thread or owner of the log.
     */
    void Flush(Thread& thread) noexcept;
#endif
};

}

#endif
