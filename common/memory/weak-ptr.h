/**
 * @file weak-ptr.h
 * @brief Holds a non-owning reference whose factory can retire it before target teardown.
 */

#ifndef COMMON_MEMORY_WEAK_PTR_H
#define COMMON_MEMORY_WEAK_PTR_H

#include "weak-reference-flag.h"
#include "../diagnostics/check.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <type_traits>
#include <utility>

namespace XOS::Common {

template <class T>
class WeakPtrFactory;

/**
 * @brief A copyable, sequence-affine reference to an object owned elsewhere.
 * @tparam T Referenced object type.
 * @details Copies and moves may cross threads. Dereference and target invalidation must occur
 *          on the same logical sequence, or the same thread when outside a sequence. Checking an
 *          unrelated thread is limited to MaybeValid(). The returned pointer does not own T.
 */
template <class T>
class WeakPtr final {
    static_assert(std::is_object_v<T>);

public:

    /**
     * @brief Construct an empty reference.
     */
    WeakPtr() noexcept = default;

    /**
     * @brief Construct an explicitly empty reference.
     */
    WeakPtr(std::nullptr_t) noexcept {
    }

    /**
     * @brief Copy the weak reference without retaining the target.
     * @param other Reference to share.
     */
    WeakPtr(const WeakPtr& other) noexcept = default;

    /**
     * @brief Transfer a weak reference and clear its source.
     * @param other Reference to move from.
     */
    WeakPtr(WeakPtr&& other) noexcept
        : address_(std::exchange(other.address_, 0)), flag_(std::move(other.flag_)) {
    }

    /**
     * @brief Convert to a qualified or base object type.
     * @tparam U Source object type convertible to T.
     * @param other Reference to share. Base conversions run on the bound sequence.
     */
    template <class U>
        requires(std::is_convertible_v<U*, T*> && !std::is_same_v<U, T>)
    WeakPtr(const WeakPtr<U>& other) noexcept
        : address_(ConvertAddress(other)), flag_(other.flag_) {
    }

    /**
     * @brief Transfer a reference while converting its object type.
     * @tparam U Source object type convertible to T.
     * @param other Reference to clear. Base conversions run on the bound sequence.
     */
    template <class U>
        requires(std::is_convertible_v<U*, T*> && !std::is_same_v<U, T>)
    WeakPtr(WeakPtr<U>&& other) noexcept
        : address_(ConvertAddress(other)), flag_(std::move(other.flag_)) {
        other.address_ = 0;
    }

    /**
     * @brief Replace the reference by sharing another generation.
     * @param other Reference to share.
     * @return This reference.
     */
    WeakPtr& operator=(const WeakPtr& other) noexcept = default;

    /**
     * @brief Replace the reference and clear the source.
     * @param other Reference to move from.
     * @return This reference.
     */
    WeakPtr& operator=(WeakPtr&& other) noexcept {
        if (this != &other) {
            address_ = std::exchange(other.address_, 0);
            flag_    = std::move(other.flag_);
        }
        return *this;
    }

    /**
     * @brief Borrow the target while this generation is valid.
     * @return Target pointer or null after invalidation or reset.
     * @pre Call on the bound execution sequence. The first access binds an unused generation.
     */
    [[nodiscard]] T* Get() const noexcept {
        return flag_ && flag_->IsValid() ? reinterpret_cast<T*>(address_) : nullptr;
    }

    /**
     * @brief Check whether the target still exists on this sequence.
     * @return True for a valid reference.
     */
    [[nodiscard]] explicit operator bool() const noexcept {
        return Get() != nullptr;
    }

    /**
     * @brief Access a valid target through the weak reference.
     * @return Target pointer. A null target fails the contract check.
     */
    [[nodiscard]] T* operator->() const noexcept {
        T* target = Get();
        CHECK(target);
        return target;
    }

    /**
     * @brief Dereference a valid target.
     * @return Borrowed target. A null target fails the contract check.
     */
    [[nodiscard]] T& operator*() const noexcept {
        return *operator->();
    }

    /**
     * @brief Compare the current target against null.
     * @param pointer Weak reference checked on its bound sequence.
     * @return True for an empty or invalidated reference.
     */
    friend bool operator==(const WeakPtr& pointer, std::nullptr_t) noexcept {
        return pointer.Get() == nullptr;
    }

    /**
     * @brief Clear this handle without invalidating other references.
     */
    void Reset() noexcept {
        address_ = 0;
        flag_.reset();
    }

    /**
     * @brief Inspect invalidation from any thread without dereferencing the object.
     * @return False once the handle is empty or its generation has been invalidated.
     * @details A true result does not keep the object alive. Call Get() on the bound sequence
     *          before accessing it. The handle itself must not be modified concurrently.
     */
    [[nodiscard]] bool MaybeValid() const noexcept {
        return flag_ && flag_->MaybeValid();
    }

    /**
     * @brief Distinguish invalidation by the factory from an explicitly empty handle.
     * @return True when this handle still observes a retired generation.
     * @pre Call on the bound execution sequence.
     */
    [[nodiscard]] bool WasInvalidated() const noexcept {
        return flag_ && !flag_->IsValid();
    }

private:

    template <class U>
    friend class WeakPtr;
    template <class U>
    friend class WeakPtrFactory;

    /**
     * @brief Bind the target address to an independently retained generation.
     * @param pointer Object address when a generation is issued.
     * @param flag Shared liveness metadata or empty for a permanently disabled factory.
     */
    WeakPtr(T* pointer, std::shared_ptr<const Detail::WeakReferenceFlag> flag) noexcept
        : address_(flag ? reinterpret_cast<std::uintptr_t>(pointer) : 0), flag_(std::move(flag)) {
    }

    /**
     * @brief Copy an address or adjust it through a live object for a base conversion.
     * @tparam U Source object type.
     * @param other Source weak reference.
     * @return Converted address or zero if an invalidated target cannot be converted.
     */
    template <class U>
    [[nodiscard]] static std::uintptr_t ConvertAddress(const WeakPtr<U>& other) noexcept {
        if constexpr (std::is_same_v<std::remove_cv_t<U>, std::remove_cv_t<T>>) {
            return other.address_;
        } else {
            // A virtual base adjustment can read the object, so validate before converting.
            auto* pointer = other.Get();
            return pointer ? reinterpret_cast<std::uintptr_t>(static_cast<T*>(pointer)) : 0;
        }
    }

    // An integer keeps copying retired addresses independent of the object's lifetime.

    /**
     * @brief Encoded target address, usable only while the generation remains valid.
     */
    std::uintptr_t address_ = 0;

    /**
     * @brief Shared validity state retained independently of the target object.
     */
    std::shared_ptr<const Detail::WeakReferenceFlag> flag_;
};

}  // namespace XOS::Common

#endif  // COMMON_MEMORY_WEAK_PTR_H
