/**
 * @file mem-number.h
 * @brief Move-only numeric arrays with explicit transfer to a soup attribute.
 */

#ifndef TS_SUBDIVISION_MEM_NUMBER_H
#define TS_SUBDIVISION_MEM_NUMBER_H

#include <algorithm>
#include <cstddef>
#include <memory>
#include <type_traits>
#include <utility>

namespace XOS::TS::Parallel {

/**
 * @brief Retains capacity between evaluations and releases contiguous new[] storage on request.
 */
template <class T>
class MemNumber final {
    static_assert(std::is_trivially_copyable_v<T>);

public:

    /**
     * @brief Initializes the mem number from the supplied parameters.
     * @param capacity Number of elements to accommodate.
     */
    MemNumber(size_t capacity = 0) {
        Reserve(capacity);
    }

    /**
     * @brief Initializes the mem number with its default state.
     */
    MemNumber(const MemNumber&) = delete;

    /**
     * @brief Assigns the supplied state to this instance.
     * @return Reference to the updated instance.
     */
    MemNumber& operator=(const MemNumber&) = delete;

    /**
     * @brief Transfers the mem number state from another instance.
     * @param other Instance whose contents can be moved.
     */
    MemNumber(MemNumber&& other) noexcept {
        *this = std::move(other);
    }

    /**
     * @brief Replaces the current state by moving from the source instance.
     * @param other Source instance whose state is moved.
     * @return Reference to the updated instance.
     */
    MemNumber& operator=(MemNumber&& other) noexcept {
        if (this != &other) {
            buffer_   = std::move(other.buffer_);
            count_    = std::exchange(other.count_, 0);
            capacity_ = std::exchange(other.capacity_, 0);
        }

        return *this;
    }

    /**
     * @brief Checks whether the mem number contains no elements.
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
     * @brief Retrieves the capacity of the mem number.
     * @return Capacity.
     */
    [[nodiscard]] size_t Capacity() const noexcept {
        return capacity_;
    }

    /**
     * @brief Accesses the contiguous element storage.
     * @return Borrowed data pointer invalidated by reallocation or destruction.
     */
    [[nodiscard]] const T* Data() const noexcept {
        return buffer_.get();
    }

    /**
     * @brief Accesses the contiguous element storage.
     * @return Borrowed data pointer invalidated by reallocation or destruction.
     */
    [[nodiscard]] T* Data() noexcept {
        return buffer_.get();
    }

    /**
     * @brief Reserves capacity for subsequent insertions.
     * @param size Number of elements.
     */
    void Reserve(size_t size) {
        if (size <= capacity_) {
            return;
        }
        auto next = std::make_unique_for_overwrite<T[]>(size);
        if (count_) {
            std::copy_n(buffer_.get(), count_, next.get());
        }
        buffer_   = std::move(next);
        capacity_ = size;
    }

    /**
     * @brief Changes the number of stored elements.
     * @param size Number of elements.
     */
    void Resize(size_t size) {
        if (!size) {
            Clear();
            return;
        }
        Reserve(size);
        count_ = size;
    }

    /**
     * @brief Discards the current contents.
     */
    void Clear() noexcept {
        buffer_.reset();
        count_ = capacity_ = 0;
    }

    /**
     * @brief Appends the supplied value to the active collection.
     * @param value Value to store or compare.
     */
    void Push(T value) {
        if (count_ == capacity_) {
            if (capacity_ > size_t(-1) / 2) {
                throw std::bad_array_new_length();
            }
            Reserve(std::max<size_t>(16, capacity_ * 2));
        }
        buffer_[count_++] = value;
    }

    /**
     * @brief Appends the supplied value to the active collection.
     * @param x X component.
     * @param y Y component.
     * @param z Z component.
     */
    void Push(float x, float y, float z)
        requires std::is_constructible_v<T, float, float, float>
    {
        Push(T(x, y, z));
    }

    /**
     * @brief Checks whether the mem number contains no elements.
     * @return True when the active range is empty.
     */
    bool empty() const noexcept {
        return Empty();
    }

    /**
     * @brief Reports the size of the mem number.
     * @return Current number of elements.
     */
    size_t size() const noexcept {
        return Count();
    }

    /**
     * @brief Changes the number of stored elements.
     * @param size Number of elements.
     */
    void resize(size_t size) {
        Resize(size);
    }

    /**
     * @brief Reserves capacity for subsequent insertions.
     * @param size Number of elements.
     */
    void reserve(size_t size) {
        Reserve(size);
    }

    /**
     * @brief Constructs a new element at the end of the active sequence.
     * @param data Underlying values or storage.
     */
    void emplace_back(const T& data) {
        Push(data);
    }

    /**
     * @brief Accesses the contiguous element storage.
     * @return Borrowed data pointer invalidated by reallocation or destruction.
     */
    void* data() noexcept {
        return Data();
    }

    /**
     * @brief Accesses the contiguous element storage.
     * @return Borrowed data pointer invalidated by reallocation or destruction.
     */
    const void* data() const noexcept {
        return Data();
    }

    /**
     * @brief Gives the backing allocation to the caller and empties this handle.
     * @return Array to release with delete[] or transfer to an owning soup attribute.
     */
    T* TransferOwnership() noexcept {
        count_ = capacity_ = 0;
        return buffer_.release();
    }

private:

    /**
     * @brief Owned buffer storage.
     */
    std::unique_ptr<T[]> buffer_;

    /**
     * @brief Number of stored elements.
     */
    size_t count_ = 0;

    /**
     * @brief Number of allocated element slots.
     */
    size_t capacity_ = 0;
};
}

#endif
