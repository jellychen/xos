/**
 * @file atomic-xcom-ptr.h
 * @brief Publishes owned component interfaces to concurrent readers and writers.
 */

#ifndef XOS_XCOM_ATOMIC_XCOM_PTR_H
#define XOS_XCOM_ATOMIC_XCOM_PTR_H

#include "thread-model.h"
#include "xcom-ptr.h"

#include <atomic>
#include <memory>
#include <utility>

namespace XOS::Xcom {

/**
 * @brief Shares a replaceable XCOM interface across threads.
 * @tparam Interface Interface tag of the published owner.
 * @details Load once before testing and using the returned pointer. Each successful load
 *          independently retains the object and its native image across replacements.
 *          Synchronize destruction of the slot against concurrent slot operations.
 */
template <class Interface = Supports>
class AtomicXComPtr final {
public:

    /**
     * @brief Owning snapshot returned by this slot.
     */
    using Pointer = XComPtr<Interface>;

    /**
     * @brief Create an empty slot.
     */
    AtomicXComPtr() noexcept = default;

    /**
     * @brief Publish an initial interface owner.
     * @param initial Interface to publish, or empty.
     * @throws std::bad_alloc If the target needs a snapshot and allocation fails.
     */
    explicit AtomicXComPtr(Pointer initial) {
        Store(std::move(initial));
    }

    /**
     * @brief Prevent copying a shared publication slot.
     */
    AtomicXComPtr(const AtomicXComPtr&) = delete;

    /**
     * @brief Prevent replacing the identity of a shared publication slot.
     * @return This slot.
     */
    AtomicXComPtr& operator=(const AtomicXComPtr&) = delete;

    /**
     * @brief Acquire an independently owning view of the currently published interface.
     * @return A snapshot that survives future writes, or an empty pointer.
     */
    [[nodiscard]] Pointer Load() const noexcept {
#if XCOM_SINGLE_THREADED
        return current_;
#else
        // The snapshot retains the slot owner before calling the component's AddRef.
        const auto owner = std::atomic_load_explicit(&current_, std::memory_order_acquire);
        return owner ? *owner : Pointer{};
#endif
    }

    /**
     * @brief Replace the published interface.
     * @param value New owner to publish, or empty to clear the slot.
     * @throws std::bad_alloc If creating the new snapshot fails. The slot is unchanged.
     */
    void Store(Pointer value) {
#if XCOM_SINGLE_THREADED
        current_ = std::move(value);
#else
        // Retire the detached owner after the atomic exchange has completed.
        static_cast<void>(Publish(std::move(value)));
#endif
    }

    /**
     * @brief Publish a new interface and acquire the previous interface.
     * @param value New owner to publish, or empty to clear the slot.
     * @return An independently owned reference to the previous interface, or empty.
     * @throws std::bad_alloc If creating the new snapshot fails. The slot is unchanged.
     */
    [[nodiscard]] Pointer Exchange(Pointer value) {
#if XCOM_SINGLE_THREADED
        return std::exchange(current_, std::move(value));
#else
        const auto previous = Publish(std::move(value));
        return previous ? *previous : Pointer{};
#endif
    }

    /**
     * @brief Clear the slot without allocating a snapshot.
     */
    void Reset() noexcept {
#if XCOM_SINGLE_THREADED
        current_.Reset();
#else
        static_cast<void>(std::atomic_exchange_explicit(
            &current_, std::shared_ptr<const Pointer>{}, std::memory_order_acq_rel));
#endif
    }

private:

#if XCOM_SINGLE_THREADED
    /**
     * @brief Current owner on the single-threaded target.
     */
    Pointer current_;
#else
    /**
     * @brief Replace a publication after acquiring the replacement's ownership.
     * @param value New pointer or empty.
     * @return Detached slot owner, destroyed after the atomic operation.
     * @throws std::bad_alloc If allocating the publication fails.
     */
    [[nodiscard]] std::shared_ptr<const Pointer> Publish(Pointer value) {
        auto next = value ? std::make_shared<const Pointer>(std::move(value)) : nullptr;
        return std::atomic_exchange_explicit(&current_, std::move(next), std::memory_order_acq_rel);
    }

    /**
     * @brief Immutable pointer owner accessed only through atomic shared-pointer operations.
     */
#if defined(__cpp_lib_atomic_shared_ptr)
    std::atomic<std::shared_ptr<const Pointer>> current_;
#else
    std::shared_ptr<const Pointer> current_;
#endif
#endif
};

}  // namespace XOS::Xcom

#endif  // XOS_XCOM_ATOMIC_XCOM_PTR_H
