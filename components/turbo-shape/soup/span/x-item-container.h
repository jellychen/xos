/**
 * @file x-item-container.h
 * @brief Owned contiguous geometry data with explicit copying, transfer and span views.
 */

#ifndef TS_SOUP_SPAN_X_ITEM_CONTAINER_H
#define TS_SOUP_SPAN_X_ITEM_CONTAINER_H

#include "x-item.h"

#include <memory>
#include <span>

namespace XOS::TS::Span {

/**
 * @brief X container for polygon soup.
 */
template <class T>
class XContainer {
public:

    /**
     * @brief Initializes the x container from the supplied parameters.
     * @param count Number of entries to process.
     */
    XContainer(size_t count = 0) {
        Resize(count);
    }

    /**
     * @brief Initializes the x container from the supplied parameters.
     * @param buffer Start of the data buffer.
     * @param bytes Bytes.
     * @param copy Whether the input is copied into owned storage.
     */
    XContainer(void* buffer, size_t bytes, bool copy = false) {
        SetBuffer(buffer, bytes, copy);
    }

    /**
     * @brief Constructs the x container from an existing instance.
     * @param other Instance to copy or compare.
     */
    XContainer(const XContainer& other) : XContainer(other.count_) {
        if (count_) {
            std::copy_n(other.Data(), count_, Data());
        }
    }

    /**
     * @brief Transfers the x container state from another instance.
     * @param other Instance whose contents can be moved.
     */
    XContainer(XContainer&& other) noexcept
        : data_(std::move(other.data_)), count_(std::exchange(other.count_, 0)) {
    }

    /**
     * @brief Assigns the supplied state to this instance.
     * @param other Source instance to copy.
     * @return Reference to the updated instance.
     */
    XContainer& operator=(XContainer other) noexcept {
        data_.swap(other.data_);
        std::swap(count_, other.count_);
        return *this;
    }

    /**
     * @brief Changes the number of stored elements.
     * @param count Number of entries to process.
     */
    void Resize(size_t count) {
        if (count == count_) {
            return;
        }
        if (!count) {
            Clear();
            return;
        }
        auto next = std::make_unique<T[]>(count);
        if (count_) {
            std::copy_n(Data(), std::min(count, count_), next.get());
        }
        data_  = std::move(next);
        count_ = count;
    }

    /**
     * @brief Imports a packed array or takes ownership of a typed allocation.
     * @param buffer Borrowed bytes for copying, or a new T[] allocation for adoption.
     * @param bytes Exact storage size, divisible by sizeof(T).
     * @param copy Copies the input before releasing current storage when true.
     * @throws std::invalid_argument If a partial element would be imported.
     */
    void SetBuffer(void* buffer, size_t bytes, bool copy = false) {
        static_assert(std::is_trivially_copyable_v<T>);
        if (bytes % sizeof(T)) {
            throw std::invalid_argument("Incomplete packed element");
        }
        if (!buffer) {
            Clear();
            return;
        }
        if (copy) {
            XContainer next(bytes / sizeof(T));
            if (bytes) {
                std::memcpy(next.Data(), buffer, bytes);
            }
            *this = std::move(next);
        } else {
            if (buffer != Data()) {
                data_.reset(static_cast<T*>(buffer));
            }
            count_ = bytes / sizeof(T);
        }
    }

    /**
     * @brief Checks whether the x container contains no elements.
     * @return True when the active range is empty.
     */
    [[nodiscard]] bool Empty() const noexcept {
        return count_ == 0;
    }

    /**
     * @brief Reports the number of stored elements.
     * @return Number of stored elements.
     */
    [[nodiscard]] size_t Count() const noexcept {
        return count_;
    }

    /**
     * @brief Discards the current contents.
     */
    void Clear() noexcept {
        data_.reset();
        count_ = 0;
    }

    /**
     * @brief Retrieves the bytes addr of the x container.
     * @return Borrowed pointer to the bytes addr, valid while its owner retains the storage.
     */
    [[nodiscard]] const void* BytesAddr() const noexcept {
        return Data();
    }

    /**
     * @brief Retrieves the bytes addr of the x container.
     * @return Borrowed pointer to the bytes addr, valid while its owner retains the storage.
     */
    [[nodiscard]] void* BytesAddr() noexcept {
        return Data();
    }

    /**
     * @brief Reports the number of bytes.
     * @return Number of bytes in the active range.
     */
    [[nodiscard]] size_t BytesCount() const noexcept {
        return sizeof(T) * count_;
    }

    /**
     * @brief Accesses the contiguous element storage.
     * @return Borrowed data pointer invalidated by reallocation or destruction.
     */
    [[nodiscard]] const T* Data() const noexcept {
        return data_.get();
    }

    /**
     * @brief Accesses the contiguous element storage.
     * @return Borrowed data pointer invalidated by reallocation or destruction.
     */
    [[nodiscard]] T* Data() noexcept {
        return data_.get();
    }

    /**
     * @brief Retrieves the view of the x container.
     * @return Computed value.
     */
    [[nodiscard]] std::span<T> View() noexcept {
        return {Data(), count_};
    }

    /**
     * @brief Retrieves the view of the x container.
     * @return Computed value.
     */
    [[nodiscard]] std::span<const T> View() const noexcept {
        return {Data(), count_};
    }

    /**
     * @brief Accesses the element at the requested position.
     * @param index Zero-based element index.
     * @return Reference to the indexed element, valid until its storage changes.
     * @throws std::out_of_range Packed element index.
     */
    const T& At(size_t index) const {
        if (index >= count_) {
            throw std::out_of_range("Packed element index");
        }

        return data_[index];
    }

    /**
     * @brief Accesses the element at the requested position.
     * @param index Zero-based element index.
     * @return Reference to the indexed element, valid until its storage changes.
     */
    T& At(size_t index) {
        return const_cast<T&>(std::as_const(*this).At(index));
    }

    /**
     * @brief Accesses the element at the supplied index.
     * @param index Zero-based element index.
     * @return Reference to the indexed element, valid until its storage changes.
     */
    const T& operator[](size_t index) const noexcept {
        return data_[index];
    }

    /**
     * @brief Accesses the element at the supplied index.
     * @param index Zero-based element index.
     * @return Reference to the indexed element, valid until its storage changes.
     */
    T& operator[](size_t index) noexcept {
        return data_[index];
    }

    /**
     * @brief Releases the currently held resources.
     * @return Exclusive ownership of the newly allocated result.
     */
    [[nodiscard]] std::unique_ptr<T[]> Release() noexcept {
        count_ = 0;
        return std::move(data_);
    }

    /**
     * @brief Resets the but not free mem.
     */
    void ResetButNotFreeMem() noexcept {
        static_cast<void>(Release().release());
    }

private:

    /**
     * @brief Backing storage for the current instance.
     */
    std::unique_ptr<T[]> data_;

    /**
     * @brief Number of stored elements.
     */
    size_t count_ = 0;
};
}

#endif
