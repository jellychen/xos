/**
 * @file handle.h
 * @brief Stable shared roots and atomic weak promotion.
 */

#ifndef COMPONENTS_MEMORA_HANDLE_H
#define COMPONENTS_MEMORA_HANDLE_H

#include "local.h"

#include <cstdlib>

namespace XOS::Memora {

/**
 * @brief Stationary root suitable for synchronized cross-thread handoff. Share its owner if needed.
 */
template <typename T, bool WeakReference>
class Handle final {
public:

    /**
     * @brief Registers a nonempty local on the corresponding heap list.
     * @param source Active local retained independently by a strong handle.
     */
    explicit Handle(const Local<T>& source) noexcept : heap_(Owner(source)) {
        /*
         * Registration cannot overlap a frozen weak list or initial root pass.
         */
        Detail::Guard lock(heap_.gate_);
        root_.Link(WeakReference ? heap_.weak_ : heap_.strong_, source.root_.cell_);
    }

    /**
     * @brief Unlinks the handle from any thread before the heap is destroyed.
     */
    ~Handle() {
        /*
         * Unlink only after all borrowers of this handle have finished.
         */
        Detail::Guard lock(heap_.gate_);
        root_.Unlink();
    }

    /**
     * @brief Preserves stable list membership.
     * @param other Existing stationary handle.
     */
    Handle(const Handle& other) = delete;

    /**
     * @brief Disallows reassignment across heaps.
     * @param other Existing handle.
     * @return Unavailable.
     */
    Handle& operator=(const Handle& other) = delete;

    /**
     * @brief Acquires a local before the collector can clear the weak slot.
     * @details Keep this handle alive throughout the call. Concurrent readers may share it.
     * @param thread Receiving attachment on the same heap.
     * @return A protected target or an empty root if expired.
     */
    [[nodiscard]] Local<T> Lock(Thread& thread) const noexcept {
        thread.Poll();
        if (&thread.heap_ != &heap_) {
            std::abort();
        }

        /*
         * Strong targets are immutable. A weak target can be cleared only after all active readers
         * have parked. Do not poll between this load and local registration.
         */
        auto* cell = root_.cell_;
#if !MEMORA_SINGLE_THREAD
        if constexpr (WeakReference) {
            if (thread.IsMarking()) [[unlikely]] {
                /*
                 * Even a transient promotion needs to trace the target's descendants. Termination
                 * and thread exit both drain this thread's private log.
                 */
                thread.Remember(cell);
            }
        }
#endif
        return Local<T>(thread, cell);
    }

private:

    /**
     * @brief Stable heap reference and registry entry. The heap outlives this handle.
     */
    Heap&        heap_;
    Detail::Root root_;

    /**
     * @brief Validates the source before taking its heap reference.
     * @param source Root on the current thread.
     * @return Borrowed heap.
     */
    static Heap& Owner(const Local<T>& source) noexcept {
        source.Check();
        return source.thread_->heap_;
    }
};

/**
 * @brief Keeps a target alive across threads, callbacks and coroutine suspension.
 */
template <typename T>
using Persistent = Handle<T, false>;

/**
 * @brief Allows collection until a successful promotion obtains a fresh local.
 */
template <typename T>
using Weak = Handle<T, true>;

}

#endif
