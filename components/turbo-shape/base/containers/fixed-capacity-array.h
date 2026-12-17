/**
 * @file fixed-capacity-array.h
 * @brief Fixed capacity array for geometry primitives.
 */

#ifndef TS_BASE_CONTAINERS_FIXED_CAPACITY_ARRAY_H
#define TS_BASE_CONTAINERS_FIXED_CAPACITY_ARRAY_H

#include "base/require.h"

namespace XOS::TS::Base {

/**
 * @brief Fixed capacity array for geometry.
 */
template <class T, unsigned int capacity>
class FixedCapacityArray final {
public:

    /**
     * @brief Initializes the fixed capacity array with its default state.
     */
    FixedCapacityArray() = default;

    /**
     * @brief Constructs the fixed capacity array from an existing instance.
     * @param other Instance to copy or compare.
     */
    FixedCapacityArray(const FixedCapacityArray& other) {
        operator=(other);
    }

    /**
     * @brief Releases the resources held by this fixed capacity array.
     */
    ~FixedCapacityArray() {
        Clear();
    }

    /**
     * @brief Assigns the supplied state to this instance.
     * @param other Source instance to copy.
     * @return Reference to the updated instance.
     */
    FixedCapacityArray& operator=(const FixedCapacityArray& other) {
        if (this == &other) {
            return *this;
        }

        Clear();

        if (other.size_ > 0) {
            auto a = reinterpret_cast<T*>(const_cast<FixedCapacityArray&>(other).buffer_);
            auto b = a + other.size_;
            std::uninitialized_copy(a, b, reinterpret_cast<T*>(buffer_));
        }
        size_ = other.size_;
        return *this;
    }

    /**
     * @brief Borrows the backing address without acquiring writable ownership.
     * @return Borrowed pointer invalidated by release or replacement of its backing storage.
     */
    const T* UnsafePtr() const {
        return reinterpret_cast<const T*>(buffer_);
    }

    /**
     * @brief Retrieves the capacity of the fixed capacity array.
     * @return Capacity.
     */
    size_t Capacity() const {
        return capacity;
    }

    /**
     * @brief Reports the size of the fixed capacity array.
     * @return Current number of elements.
     */
    size_t Size() const {
        return size_;
    }

    /**
     * @brief Checks whether the fixed capacity array contains no elements.
     * @return True when the active range is empty.
     */
    bool Empty() const {
        return 0 == size_;
    }

    /**
     * @brief Retrieves the full of the fixed capacity array.
     * @return True if the requested operation succeeds.
     */
    bool Full() const {
        return capacity == size_;
    }

    /**
     * @brief Discards the current contents.
     */
    void Clear() {
        if (size_ > 0) {
            auto ptr = reinterpret_cast<T*>(buffer_);
            assert(nullptr != ptr);
            std::destroy(ptr, ptr + size_);
            size_ = 0;
        }
    }

    /**
     * @brief Accesses the element at the requested position.
     * @param index Zero-based element index.
     * @return Reference to the indexed element, valid until its storage changes.
     * @throws std::out_of_range Index out of range.
     */
    T& at(size_t index) {
        if (index >= size_) {
            throw std::out_of_range("index out of range");
        }

        return *(reinterpret_cast<T*>(buffer_) + index);
    }

    /**
     * @brief Accesses the element at the requested position.
     * @param index Zero-based element index.
     * @return Reference to the indexed element, valid until its storage changes.
     */
    const T& at(size_t index) const {
        return const_cast<FixedCapacityArray*>(this)->at(index);
    }

    /**
     * @brief Accesses the element at the supplied index.
     * @param index Zero-based element index.
     * @return Reference to the indexed element, valid until its storage changes.
     */
    T& operator[](size_t index) {
        return at(index);
    }

    /**
     * @brief Accesses the element at the supplied index.
     * @param index Zero-based element index.
     * @return Reference to the indexed element, valid until its storage changes.
     */
    const T& operator[](size_t index) const {
        return at(index);
    }

    /**
     * @brief Changes the number of stored elements.
     * @param size Number of elements.
     * @throws std::invalid_argument Size > capacity.
     */
    void Resize(size_t size) {
        if (size_ == size) {
            return;
        }

        if (size > capacity) {
            throw std::invalid_argument("size > capacity");
        }

        if (size > size_) {
            auto a = reinterpret_cast<T*>(buffer_) + size_;
            auto b = reinterpret_cast<T*>(buffer_) + size;
            std::uninitialized_default_construct(a, b);
        } else {
            auto a = reinterpret_cast<T*>(buffer_) + size;
            auto b = reinterpret_cast<T*>(buffer_) + size_;
            std::destroy(a, b);
        }
        size_ = size;
    }

    /**
     * @brief Changes the number of stored elements.
     * @param size Number of elements.
     * @param value Value to store or compare.
     * @throws std::invalid_argument Size > capacity.
     */
    void Resize(size_t size, const T& value) {
        if (size_ == size) {
            return;
        }

        if (size > capacity) {
            throw std::invalid_argument("size > capacity");
        }

        if (size > size_) {
            auto a = reinterpret_cast<T*>(buffer_) + size_;
            auto b = reinterpret_cast<T*>(buffer_) + size;
            std::uninitialized_fill(a, b, value);
        } else {
            auto a = reinterpret_cast<T*>(buffer_) + size;
            auto b = reinterpret_cast<T*>(buffer_) + size_;
            std::destroy(a, b);
        }
        size_ = size;
    }

    /**
     * @brief Performs the fill remain step for geometry.
     */
    void FillRemain() {
        return Resize(capacity);
    }

    /**
     * @brief Performs the fill remain step for geometry.
     * @param value Value to store or compare.
     */
    void FillRemain(const T& value) {
        return Resize(capacity, value);
    }

    /**
     * @brief Appends a new element at the end of the sequence.
     * @param value Value to store or compare.
     * @throws std::runtime_error FixedCapacityArray is full.
     */
    void push_back(const T& value) {
        if (size_ == capacity) {
            throw std::runtime_error("FixedCapacityArray is full");
        }
        auto a = reinterpret_cast<T*>(buffer_) + size_;
        auto b = a + 1;
        std::uninitialized_fill(a, b, value);
        size_++;
    }

    /**
     * @brief Constructs a new element at the end of the active sequence.
     * @param value Value to store or compare.
     * @throws std::runtime_error FixedCapacityArray is full.
     */
    void emplace_back(T&& value) {
        if (size_ == capacity) {
            throw std::runtime_error("FixedCapacityArray is full");
        }
        auto a = &value;
        auto b = a + 1;
        std::uninitialized_move(a, b, reinterpret_cast<T*>(buffer_) + size_);
        size_++;
    }

    /**
     * @brief Removes the back.
     * @throws std::runtime_error FixedCapacityArray is empty.
     */
    void RemoveBack() {
        if (size_ == 0) {
            throw std::runtime_error("FixedCapacityArray is empty");
        }
        auto a = reinterpret_cast<T*>(buffer_) + size_ - 1;
        auto b = a + 1;
        std::destroy(a, b);
        size_--;
    }

protected:

    /**
     * @brief Number of active elements.
     */
    unsigned int size_ = 0;

    /**
     * @brief Pointer to the buffer.
     */
    alignas(T) unsigned char buffer_[sizeof(T) * capacity];
};

}

#endif
