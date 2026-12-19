/**
 * @file cow-shared-ptr.h
 * @brief Reference-counted storage with explicit copy-on-write notifications.
 */

#ifndef TS_BASE_MEM_COW_SHARED_PTR_H
#define TS_BASE_MEM_COW_SHARED_PTR_H

#include "cow-accessor.h"
#include "status.h"

#include <memory>
#include <stdexcept>

namespace XOS::TS::Base::Storage {

/**
 * @brief Shares immutable values between snapshots. Mutable access first acquires private storage.
 */
template <class T>
class CowSharedPtr final {
public:

    /**
     * @brief Constructs an instance with default storage.
     * @return A new instance with independently owned storage.
     */
    [[nodiscard]] static CowSharedPtr MakeDefault() {
        CowSharedPtr result;
        result.value_ = std::make_shared<T>();
        return result;
    }

    /**
     * @brief Borrows the backing address without acquiring writable ownership.
     * @return Borrowed pointer invalidated by release or replacement of its backing storage.
     */
    [[nodiscard]] const T* UnsafePtr() const noexcept {
        return value_.get();
    }

    /**
     * @brief Checks whether the COW shared ptr contains no elements.
     * @return True when the active range is empty.
     */
    [[nodiscard]] bool Empty() const noexcept {
        return !value_;
    }

    /**
     * @brief Checks whether the handle refers to a valid value.
     * @return True for a valid handle.
     */
    operator bool() const noexcept {
        return bool(value_);
    }

    /**
     * @brief Restores the initial state.
     */
    void Reset() noexcept {
        value_.reset();
    }

    /**
     * @brief Copies the current contents to independent storage.
     * @return Independent copy of the stored value.
     */
    [[nodiscard]] CowSharedPtr Clone() const {
        CowSharedPtr result;
        if (value_) {
            result.value_ = std::make_shared<T>(*value_);
        }

        return result;
    }

    /**
     * @brief Borrows the stored value and detaches it when writable access is requested.
     * @param forWrite Whether to detach shared storage before returning mutable access.
     * @return Non-owning pointer to the stored value, or null if this handle is empty.
     */
    [[nodiscard]] T* Get(bool forWrite = true) {
        if (forWrite) {
            MakeIndependent();
        }

        return value_.get();
    }

    /**
     * @brief Borrows the current value without detaching shared storage.
     * @return Non-owning pointer to the stored value, or null if this handle is empty.
     */
    [[nodiscard]] const T* Get() const noexcept {
        return value_.get();
    }

    /**
     * @brief Provides access to the referenced object.
     * @return Non-owning pointer to the stored value, or null if this handle is empty.
     */
    [[nodiscard]] T* operator->() {
        return Get(true);
    }

    /**
     * @brief Provides access to the referenced object.
     * @return Non-owning pointer to the stored value, or null if this handle is empty.
     */
    [[nodiscard]] const T* operator->() const noexcept {
        return Get();
    }

    /**
     * @brief Borrows an element without requesting mutable storage.
     * @return Reference to the indexed element, valid until its storage changes.
     * @throws std::runtime_error Empty copy-on-write value.
     */
    [[nodiscard]] const T& Ref() const {
        if (!value_) {
            throw std::runtime_error("Empty copy-on-write value");
        }

        return *value_;
    }

    /**
     * @brief Skips unchanged assignments and detaches shared storage only when the value changes.
     * @param value Value to store or compare.
     */
    void Set(const T& value) {
        if (!value_) {
            value_ = std::make_shared<T>(value);
        } else if (value != *value_) {
            *Get(true) = value;
        }
    }

    /**
     * @brief Checks whether mutable access can proceed without copying shared storage.
     * @return True if the requested operation succeeds.
     */
    [[nodiscard]] bool Independent() const noexcept {
        return value_.use_count() <= 1;
    }

    /**
     * @brief Detaches the writable state from any existing snapshots.
     */
    void MakeIndependent() {
        if (Independent()) {
            return;
        }
        value_ = std::make_shared<T>(*value_);
        if (auto* scope = Status::Current()) {
            scope->MarkDataChanged();
        }
    }

    /**
     * @brief Creates an accessor that retains the logical slot across page detachment.
     * @return Non-owning accessor valid only while the container and index remain valid.
     */
    [[nodiscard]] CowAccessor<CowSharedPtr, T> Access() {
        return {this};
    }

private:

    /*
     * The segmented column compares control blocks without handing a mutable page
     * or an additional strong owner to a drag session.
     */
    template <class, std::size_t>
    friend class CowSegmentsContainer;

    /**
     * @brief Stored value shared until writable access is requested.
     */
    std::shared_ptr<T> value_;
};
}

#endif
