/**
 * @file timer-callback.h
 * @brief Stores a movable timer target without copying user objects under a queue lock.
 */

#ifndef COMMON_TIMER_TIMER_CALLBACK_H
#define COMMON_TIMER_TIMER_CALLBACK_H

#include <cstddef>
#include <cstring>
#include <functional>
#include <memory>
#include <new>
#include <type_traits>
#include <utility>

namespace XOS::Common::Detail {

/**
 * @brief Owns one target. Small trivial captures travel inline and other targets stay at a
 *        stable address until their final destruction outside the scheduler lock.
 */
class TimerCallback final {
public:

    /**
     * @brief Construct an unused slot.
     */
    TimerCallback() noexcept = default;

    /**
     * @brief Prepare the target before acquiring a scheduler lock.
     * @tparam Callable Invocable target type.
     * @param callback Callable copied or moved into storage.
     * @throws Any exception from constructing or allocating the target.
     */
    template <class Callable>
        requires(!std::is_same_v<std::decay_t<Callable>, TimerCallback>)
    explicit TimerCallback(Callable&& callback) {
        using Target = std::decay_t<Callable>;
        if constexpr (
            std::is_pointer_v<std::remove_reference_t<Callable>> ||
            std::is_same_v<Target, std::function<void()>>) {
            if (!callback) {
                return;
            }
        }

        /*
         * Only implicit-lifetime, trivially copyable targets can be relocated with memcpy.
         * Complex targets are transferred by pointer so a move never executes user code.
         */
        if constexpr (
            sizeof(Target) <= sizeof(data_) && alignof(Target) <= alignof(void*) &&
            std::is_trivially_copyable_v<Target> &&
            std::is_trivially_copy_constructible_v<Target>) {
            std::construct_at(reinterpret_cast<Target*>(data_), std::forward<Callable>(callback));
            static constexpr Operations kInline = {&InvokeInline<Target>, nullptr};
            operations_                         = &kInline;
        } else {
            static_assert(sizeof(Target*) <= sizeof(data_));
            auto* target = ::new Target(std::forward<Callable>(callback));
            std::memcpy(data_, &target, sizeof(target));
            static constexpr Operations kOwned = {&InvokeOwned<Target>, &DestroyOwned<Target>};
            operations_                        = &kOwned;
        }
    }

    /**
     * @brief Transfer ownership without invoking the target's move constructor.
     * @param other Slot left empty after transfer.
     */
    TimerCallback(TimerCallback&& other) noexcept
        : operations_(std::exchange(other.operations_, nullptr)) {
        std::memcpy(data_, other.data_, sizeof(data_));
    }

    /**
     * @brief Replace the current target by transferring ownership.
     * @param other Slot left empty after transfer.
     * @return This slot.
     */
    TimerCallback& operator=(TimerCallback&& other) noexcept {
        if (this != &other) {
            Reset();
            operations_ = std::exchange(other.operations_, nullptr);
            std::memcpy(data_, other.data_, sizeof(data_));
        }
        return *this;
    }

    /**
     * @brief Release the owned target.
     */
    ~TimerCallback() {
        Reset();
    }

    /**
     * @brief Disarm the slot before releasing any owned captures.
     */
    void Reset() noexcept {
        const auto* operations = std::exchange(operations_, nullptr);
        if (operations && operations->destroy_) {
            operations->destroy_(data_);
        }
    }

    /**
     * @brief Test whether the slot holds a callback.
     * @return True when the slot can be invoked.
     */
    explicit operator bool() const noexcept {
        return operations_ != nullptr;
    }

    /**
     * @brief Invoke a nonempty slot as an lvalue, preserving mutable interval state.
     * @throws Any exception raised by the target.
     */
    void operator()() {
        operations_->invoke_(data_);
    }

private:

    /**
     * @brief Per-type dispatch functions shared by all slots of that type.
     */
    struct Operations {
        /**
         * @brief Invoke a live target in the supplied storage.
         */
        void (*invoke_)(std::byte*);

        /**
         * @brief Destroy an indirectly stored target, or null for inline storage.
         */
        void (*destroy_)(std::byte*) noexcept;
    };

    /**
     * @brief Invoke a target stored directly in the slot.
     * @tparam Target Trivially relocatable callable type.
     * @param data Bytes containing the live target.
     * @throws Any exception raised by the target.
     */
    template <class Target>
    static void InvokeInline(std::byte* data) {
        std::invoke(*std::launder(reinterpret_cast<Target*>(data)));
    }

    /**
     * @brief Recover a typed pointer without aliasing the byte buffer.
     * @tparam Target Allocated callable type.
     * @param data Bytes containing the pointer representation.
     * @return Pointer owned by the slot.
     */
    template <class Target>
    static Target* Owned(std::byte* data) noexcept {
        Target* target;
        std::memcpy(&target, data, sizeof(target));
        return target;
    }

    /**
     * @brief Invoke a target retained at its original address.
     * @tparam Target Allocated callable type.
     * @param data Storage for the owning pointer.
     * @throws Any exception raised by the target.
     */
    template <class Target>
    static void InvokeOwned(std::byte* data) {
        std::invoke(*Owned<Target>(data));
    }

    /**
     * @brief Release an indirectly stored target exactly once.
     * @tparam Target Allocated callable type.
     * @param data Storage for the owning pointer.
     */
    template <class Target>
    static void DestroyOwned(std::byte* data) noexcept {
        ::delete Owned<Target>(data);
    }

    /**
     * @brief Inline space for two pointers, or one pointer to a larger target.
     */
    alignas(void*) std::byte data_[2 * sizeof(void*)];

    /**
     * @brief Null for an empty or moved-from slot.
     */
    const Operations* operations_ = nullptr;
};

}  // namespace XOS::Common::Detail

#endif  // COMMON_TIMER_TIMER_CALLBACK_H
