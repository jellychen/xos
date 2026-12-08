/**
 * @file cancelable-callback.h
 * @brief Issues callback handles that a sequence-affine owner can revoke.
 */

#ifndef COMMON_FUNCTIONAL_CANCELABLE_CALLBACK_H
#define COMMON_FUNCTIONAL_CANCELABLE_CALLBACK_H

#include "once-callback.h"
#include "repeating-callback.h"
#include "../diagnostics/check.h"
#include "../memory/weak-ptr-factory.h"
#include "../thread/sequence-token.h"

#include <concepts>
#include <cstdint>
#include <utility>

namespace XOS::Common {
namespace Detail {

/**
 * @brief Select a supported void-returning callback type.
 * @tparam CallbackType Either a Common once callback or a Common repeating callback.
 */
template <class CallbackType>
class CancelableCallback;

/**
 * @brief Retains a callback and revokes issued handles on cancellation, replacement or teardown.
 * @tparam CallbackTemplate Callback ownership model.
 * @tparam Args Arguments forwarded when an issued handle runs.
 * @details Construct, operate, invoke and destroy the owner on the same logical sequence.
 *          Issued handles may be transported or destroyed on a different sequence.
 */
template <template <class> class CallbackTemplate, class... Args>
    requires(
        std::same_as<CallbackTemplate<void(Args...)>, OnceCallback<void(Args...)>> ||
        std::same_as<CallbackTemplate<void(Args...)>, RepeatingCallback<void(Args...)>>)
class CancelableCallback<CallbackTemplate<void(Args...)>> final {
public:

    /**
     * @brief Callback type owned and returned by this wrapper.
     */
    using CallbackType = CallbackTemplate<void(Args...)>;

    /**
     * @brief Create an empty callback owner bound to the current sequence.
     */
    CancelableCallback() noexcept = default;

    /**
     * @brief Retain a callback on the current sequence.
     * @param callback Nonempty callback to wrap.
     */
    explicit CancelableCallback(CallbackType callback) noexcept : callback_(std::move(callback)) {
        CHECK(callback_);
    }

    /**
     * @brief Revoke handles before releasing the wrapped target on its owning sequence.
     */
    ~CancelableCallback() {
        CheckSequence();
    }

    /**
     * @brief Keep ownership and issued handles at a stable address.
     * @param other Owner that would otherwise be copied.
     */
    CancelableCallback(const CancelableCallback& other) = delete;

    /**
     * @brief Prevent replacing the identity of this callback owner.
     * @param other Owner that would otherwise be copied.
     * @return This owner.
     */
    CancelableCallback& operator=(const CancelableCallback& other) = delete;

    /**
     * @brief Revoke all handles and release the current callback.
     */
    void Cancel() noexcept {
        Replace({});
    }

    /**
     * @brief Check whether a current callback can still be issued.
     * @return True when empty, cancelled or already consumed.
     */
    [[nodiscard]] bool IsCancelled() const noexcept {
        CheckSequence();
        return !callback_;
    }

    /**
     * @brief Revoke old handles and install a new callback.
     * @param callback Nonempty replacement.
     */
    void Reset(CallbackType callback) noexcept {
        CHECK(callback);
        Replace(std::move(callback));
    }

    /**
     * @brief Issue a revocable callback that forwards arguments on the owning sequence.
     * @return An empty callback when cancelled, or a handle that skips a revoked generation.
     * @throws std::bad_alloc If handle storage cannot be allocated.
     */
    [[nodiscard]] CallbackType GetCallback() const {
        if (IsCancelled()) {
            return {};
        }
        auto weak = factory_.GetWeakPtr();
        CHECK(weak.Get() == this);
        return CallbackType([weak = std::move(weak)](Args&&... args) {
            if (const auto* owner = weak.Get()) {
                owner->Forward(std::forward<Args>(args)...);
            }
        });
    }

private:

    /**
     * @brief Validate access against the logical sequence at construction.
     */
    void CheckSequence() const noexcept {
        CHECK(sequence_ == CurrentSequenceToken());
    }

    /**
     * @brief Publish a replacement before running cleanup from the previous callback.
     * @param replacement New callback, or empty to cancel.
     */
    void Replace(CallbackType replacement) noexcept {
        CheckSequence();
        factory_.InvalidateWeakPtrs();
        // Old captures may reenter this owner when released.
        const auto retired = std::exchange(callback_, std::move(replacement));
    }

    /**
     * @brief Invoke a live handle and consume the entire generation for a once callback.
     * @param args Invocation arguments.
     * @throws Any exception from the wrapped callback.
     */
    void Forward(Args&&... args) const {
        if constexpr (std::same_as<CallbackType, OnceCallback<void(Args...)>>) {
            factory_.InvalidateWeakPtrs();
            // Disengage before argument conversion or the target can reenter this owner.
            auto current = std::move(callback_);
            std::move(current).Run(std::forward<Args>(args)...);
        } else {
            // Argument conversion can also reset the owner before Run() acquires the target.
            const auto current = callback_;
            current.Run(std::forward<Args>(args)...);
        }
    }

    // Sequence identity, current target, and weak factory destroyed before the target.

    /**
     * @brief Sequence token used to enforce access on the owning sequence.
     */
    const std::uint64_t sequence_ = CurrentSequenceToken();

    /**
     * @brief Current callback retained until cancellation, reset, or one-shot dispatch.
     */
    mutable CallbackType callback_;

    /**
     * @brief Invalidates outstanding wrappers before the stored callback is released.
     */
    mutable WeakPtrFactory<CancelableCallback> factory_{this};
};

}  // namespace Detail

/**
 * @brief A sequence-affine owner that allows at most one issued handle to invoke its target.
 * @tparam Signature A void-returning function signature.
 */
template <class Signature>
using CancelableOnceCallback = Detail::CancelableCallback<OnceCallback<Signature>>;

/**
 * @brief A sequence-affine owner of a revocable, repeatedly invocable target.
 * @tparam Signature A void-returning function signature.
 */
template <class Signature>
using CancelableRepeatingCallback = Detail::CancelableCallback<RepeatingCallback<Signature>>;

/**
 * @brief Cancelable once callback without arguments.
 */
using CancelableOnceClosure = CancelableOnceCallback<void()>;

/**
 * @brief Cancelable repeating callback without arguments.
 */
using CancelableRepeatingClosure = CancelableRepeatingCallback<void()>;

}  // namespace XOS::Common

#endif  // COMMON_FUNCTIONAL_CANCELABLE_CALLBACK_H
