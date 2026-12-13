/**
 * @file thread.h
 * @brief Cooperative thread attachment, safepoints and unmanaged calls.
 */

#ifndef COMPONENTS_MEMORA_THREAD_H
#define COMPONENTS_MEMORA_THREAD_H

#include "heap.h"
#include "native-scope.h"
#include "root-range.h"

#include <array>
#include <cstdlib>
#include <cstdint>
#include <functional>
#include <utility>

namespace XOS::Memora {

template <typename T>
class Local;
template <typename T>
class Batch;
#if !MEMORA_SINGLE_THREAD
class Task;
#endif

/**
 * @brief Stack-scoped attachment for a single OS thread. Never transfer it or its locals.
 */
class Thread final {
public:

    /**
     * @brief Attaches to the shared default heap.
     * @throws std::system_error if the default worker cannot start.
     */
    Thread() : Thread(Heap::Default()) {
    }

    /**
     * @brief Creates a rooted value on this thread. Include memora.h for the typed API.
     * @param args Forwarded constructor arguments.
     * @return Local handle, empty when the allocation budget is exhausted.
     * @throws Propagates errors from the value constructor.
     */
    template <typename T, typename... Args>
    [[nodiscard]] Local<T> Make(Args&&... args) {
        return Local<T>::Make(*this, std::forward<Args>(args)...);
    }

    /**
     * @brief Reserves a reusable group of local roots on this thread.
     * @param capacity Maximum simultaneous roots.
     * @return Nontransferable batch, with zero capacity on storage failure.
     */
    template <typename T>
    [[nodiscard]] Batch<T> MakeBatch(std::size_t capacity) noexcept {
        return Batch<T>(*this, capacity);
    }

    /**
     * @brief Joins a heap after any current pause.
     * @param heap Heap that outlives this attachment.
     */
    explicit Thread(Heap& heap) noexcept;

    /**
     * @brief Flushes outstanding work and returns cached pages after the last local dies.
     */
    ~Thread();

    /**
     * @brief Prevents duplicate registrations.
     * @param other Existing thread.
     */
    Thread(const Thread& other) = delete;

    /**
     * @brief Keeps the registry node at a fixed address.
     * @param other Existing thread.
     * @return Unavailable.
     */
    Thread& operator=(const Thread& other) = delete;

    /**
     * @brief Cooperates with pending pauses. Call from bounded intervals in long loops.
     */
    void Poll() noexcept {
        CheckActive();
#if MEMORA_SINGLE_THREAD
        if (heap_.requested_) [[unlikely]] {
            Collect();
        }
#else

        /*
         * This flag requests a park. The gate in Park publishes all phase and root changes.
         */
        if (heap_.stopping_.load(std::memory_order_relaxed)) [[unlikely]] {
            Park();
        }
#endif
    }

    /**
     * @brief Runs or waits for a fresh cycle while the managed roots stay frozen.
     */
    void Collect() noexcept;

    /**
     * @brief Requests an asynchronous collection on this attachment's heap.
     */
    void RequestCollection() noexcept {
        heap_.RequestCollection();
    }

    /**
     * @brief Freezes managed access before blocking. Prefer NativeScope for early exits.
     * @details Nesting is supported. Pair every entry with LeaveNative on this thread.
     */
    void EnterNative() noexcept;

    /**
     * @brief Ends the matching native region and rejoins at the outermost boundary.
     */
    void LeaveNative() noexcept;

    /**
     * @brief Freezes roots while executing blocking or foreign code. Never touch this context or
     * its locals inside the call.
     * @param function Native callable operating only on unmanaged data.
     * @param args Arguments forwarded without copying.
     * @return Native result with its original ownership.
     * @throws Propagates callable errors after reentry.
     * @details Example: thread.CallNative([&] { worker.join(); });
     */
    template <typename F, typename... Args>
    decltype(auto) CallNative(F&& function, Args&&... args) {
        /*
         * The guard rejoins on value return, reference return and exception unwinding.
         */
        NativeScope guard(*this);
        return std::invoke(std::forward<F>(function), std::forward<Args>(args)...);
    }

#if !MEMORA_SINGLE_THREAD

    /**
     * @brief Starts a worker with a protected target and automatically attaches it to this heap.
     * @param source Nonempty root owned by this context.
     * @param function Callable accepting the child Thread and child Local by reference.
     * @return Scoped worker that joins on destruction. Call Join to receive exceptions.
     * @throws Propagates errors creating the shared root, callable or system thread.
     * @details Example: auto job = gc.Spawn(root, [](auto& child, auto& local) { child.Collect();
     * });
     */
    template <typename T, typename F>
    [[nodiscard]] Task Spawn(const Local<T>& source, F&& function);
#endif

private:

#if !MEMORA_SINGLE_THREAD
    friend class Task;

    /**
     * @brief Number of outstanding joins that still borrow this attachment.
     */
    std::size_t tasks_ = 0;
#endif
    friend class Heap;
    template <typename T>
    friend class Local;
    template <typename T>
    friend class Batch;
    template <typename T, bool WeakReference>
    friend class Handle;

    /**
     * @brief Parent heap and registry chain, protected while the thread is inactive.
     */
    Heap&   heap_;
    Thread* next_ = nullptr;
#if !MEMORA_SINGLE_THREAD

    /**
     * @brief Identifies accidental cross-thread local use in diagnostic builds.
     */
    const std::thread::id owner_ = std::this_thread::get_id();
#endif

    /**
     * @brief Only the owning thread may change the local root list while running.
     */
    Detail::Root roots_;

    /**
     * @brief Sentinel for active batches. Only initialized prefixes are precise roots.
     */
    Detail::RootRange ranges_;

    /**
     * @brief Local recycling counter transferred only while the root list is frozen.
     */
    std::uint64_t recycled_ = 0;

    /**
     * @brief Keeps the access check to one comparison. Only the owner can enter a transaction.
     */
    enum class State : std::uint8_t {
        /**
         * @brief Roots are frozen for a pause, collection or native call.
         */
        FROZEN,

        /**
         * @brief The attachment may access managed storage and acknowledge a pause.
         */
        ACTIVE,

        /**
         * @brief A constructor or batch callback cannot reenter the heap or park.
         */
        BUSY
    };

    /**
     * @brief Only the owning system thread inspects the state, including nested attachment checks.
     */
    State state_ = State::FROZEN;

    /**
     * @brief Owner-only nesting depth. Only outer transitions change the heap running count.
     */
    std::size_t native_depth_ = 0;

    /**
     * @brief Set on a page request and consumed at the next snapshot for pressure estimates.
     */
    bool allocating_ = false;

    /**
     * @brief Small associative cache of exclusive allocation spans.
     */
    std::array<Detail::Span*, 4> cache_{};

    /**
     * @brief Round-robin victim for workloads with more layouts than cache entries.
     */
    std::size_t victim_ = 0;

    /**
     * @brief Already charged, fully empty pages of the most recently leased type.
     */
    std::array<Detail::Span*, 3> reserve_{};
    std::size_t                  reserved_ = 0;

    /**
     * @brief Rejects managed access from a native region or a non-reentrant transaction.
     */
    void CheckActive() const noexcept {
#if !MEMORA_SINGLE_THREAD && !defined(NDEBUG)
        if (owner_ != std::this_thread::get_id()) {
            std::abort();
        }
#endif
        if (state_ != State::ACTIVE) [[unlikely]] {
            std::abort();
        }
    }

    /**
     * @brief Acquires a non-full page for one construction.
     * @param layout Permanent type descriptor.
     * @return Exclusive page or null after a failed collection retry.
     */
    Detail::Span* Refill(const Detail::Layout& layout) noexcept;

#if !MEMORA_SINGLE_THREAD

    /**
     * @brief Overwritten edges and promoted weak targets awaiting batched discovery.
     */
    std::array<Detail::Cell*, 512> log_;
    std::size_t                    logged_ = 0;

    /**
     * @brief Tests the phase while a running thread prevents transitions.
     * @return True if writes must retain deleted edges.
     */
    bool IsMarking() const noexcept {
        return heap_.marking_;
    }

    /**
     * @brief Publishes an overwritten edge or a weak promotion before any safepoint.
     * @param old Previous field target, promoted target or null.
     */
    void Remember(Detail::Cell* old) noexcept {
        /*
         * Only objects from the current snapshot need a discovery record.
         */
        if (old && old->span_->snapshot_) {
            log_[logged_++] = old;
            if (logged_ == log_.size()) {
                heap_.Flush(*this);
            }
        }
    }

#endif

    /**
     * @brief Waits until the active stop request is released.
     */
    void Park() noexcept;

#if !MEMORA_SINGLE_THREAD

    /**
     * @brief Rejoins managed execution once the current pause permits it.
     * @param lock Registry lock held since the participant left the running set or returned from
     * native code.
     */
    void Resume(std::unique_lock<Detail::Mutex>& lock) noexcept;
#endif

    /**
     * @brief Makes the local list immutable before entering unmanaged code.
     */
    void Leave() noexcept;

    /**
     * @brief Removes this participant from the running set while holding the heap gate.
     */
    void Deactivate() noexcept;

    /**
     * @brief Rejoins only after the current pause has completed.
     */
    void Enter() noexcept;
};

}

#endif
