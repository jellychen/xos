/**
 * @file handle.h
 * @brief Defines opaque borrowed and owned references for the template boundary.
 */

#ifndef COMPONENTS_INTERPRETER_PY_HANDLE_H
#define COMPONENTS_INTERPRETER_PY_HANDLE_H

#include <memory>
#include <string_view>
#include <utility>

/*
 * The opaque tag keeps argument arrays ABI-compatible without including Python headers.
 */
struct _object;

namespace XOS::Python {

class Object;

namespace Detail {

/**
 * @brief A non-owning reference valid while the owner remains alive under the lock.
 */
using Handle = _object*;

/**
 * @brief A single temporary reference whose enclosing lock must outlive it.
 * @details The single pointer can be handed directly to a stealing VM operation.
 */
class Owned final {
public:

    /**
     * @brief Start with no reference.
     */
    Owned() noexcept = default;

    /**
     * @brief Adopt a new backend reference.
     * @param value Reference to own, or null for an empty owner.
     */
    explicit Owned(Handle value) noexcept : value_(value) {
    }

    /**
     * @brief Transfer a reference without touching its count.
     * @param other Owner left empty after the transfer.
     */
    Owned(Owned&& other) noexcept : value_(other.Take()) {
    }

    /**
     * @brief Replace the owned reference and release its predecessor.
     * @param other Owner left empty after the transfer.
     * @return This owner.
     */
    Owned& operator=(Owned&& other) noexcept {
        if (this != &other) {
            /*
             * Install the new reference before releasing the old one.
             */
            Owned previous(std::move(*this));
            value_ = other.Take();
        }
        return *this;
    }

    /**
     * @brief Release the reference if it was not transferred.
     */
    ~Owned() {
        if (value_) {
            Drop(value_);
        }
    }

    /**
     * @brief Check whether this temporary owns a reference.
     * @return True for a non-null reference.
     */
    explicit operator bool() const noexcept {
        return value_ != nullptr;
    }

    /**
     * @brief Borrow the current reference.
     * @return Pointer valid until this owner changes or is destroyed.
     */
    [[nodiscard]] Handle Get() const noexcept {
        return value_;
    }

    /**
     * @brief Relinquish the reference without decrementing its count.
     * @return Reference transferred to the caller, possibly null.
     */
    [[nodiscard]] Handle Take() noexcept {
        return std::exchange(value_, nullptr);
    }

private:

    /**
     * @brief Release one reference with the lock held.
     * @param value Non-null owned reference.
     */
    static void Drop(Handle value) noexcept;

    /**
     * @brief Owned VM pointer, null after transfer.
     */
    Handle value_ = nullptr;
};

/**
 * @brief Consume the pending Python exception, preserving its traceback.
 * @throws Error Always, with the Python diagnostic.
 */
[[noreturn]] void Raise();

/**
 * @brief Claim a new reference or translate its failure immediately.
 * @param value New reference, null on failure.
 * @return Owned reference.
 * @throws Error If the backend returned null.
 */
[[nodiscard]] inline Owned Check(Handle value) {
    if (!value) [[unlikely]] {
        Raise();
    }
    return Owned(value);
}

/**
 * @brief Retain a borrowed reference for a new owner.
 * @param value Non-null borrowed object.
 * @return Independent strong reference.
 */
[[nodiscard]] Owned Retain(Handle value) noexcept;

/**
 * @brief Obtain a live object for a call without changing its reference count.
 * @param object Host handle borrowed until the call returns.
 * @return Borrowed non-null reference.
 * @throws std::logic_error For a moved-from handle.
 */
[[nodiscard]] Handle Borrow(const Object& object);

/**
 * @brief Convert a Python value into an owned host result.
 * @param value Non-null borrowed reference.
 * @return Converted host data or a retained object.
 * @throws std::exception If conversion fails.
 */
template <class T>
[[nodiscard]] T Read(Handle value);

/**
 * @brief Convert a host argument into a temporary Python reference.
 * @param value Data borrowed or moved for this conversion.
 * @return Strong reference to the converted value.
 * @throws std::exception If conversion fails.
 */
template <class T>
[[nodiscard]] Owned Write(T&& value);

}
}

#endif
