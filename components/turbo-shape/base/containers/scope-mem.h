/**
 * @file scope-mem.h
 * @brief Scope mem for geometry primitives.
 */

#ifndef TS_BASE_CONTAINERS_SCOPE_MEM_H
#define TS_BASE_CONTAINERS_SCOPE_MEM_H

#include "base/require.h"

namespace XOS::TS::Base {

/**
 * @brief Scope mem for geometry.
 */
template <class T, typename std::enable_if<std::is_arithmetic<T>::value>::type* = nullptr>
class ScopeMem final {
public:

    /**
     * @brief Initializes the scope mem with its default state.
     */
    ScopeMem() = default;

    /**
     * @brief Initializes the scope mem from the supplied parameters.
     * @param data Underlying values or storage.
     * @param size Number of elements.
     */
    ScopeMem(T* data, size_t size) : data_(data), size_(size) {
    }

    /**
     * @brief Transfers the scope mem state from another instance.
     * @param other Instance whose contents can be moved.
     */
    ScopeMem(ScopeMem&& other) {
        operator=(std::move(other));
    }

    /**
     * @brief Replaces the current state by moving from the source instance.
     * @param other Source instance whose state is moved.
     * @return Reference to the updated instance.
     */
    ScopeMem& operator=(ScopeMem&& other) {
        Dispose();
        data_       = other.data_;
        size_       = other.size_;
        other.data_ = nullptr;
        other.size_ = 0;
        return *this;
    }

    /**
     * @brief Releases the resources held by this scope mem.
     */
    ~ScopeMem() {
        Dispose();
    }

    /**
     * @brief Checks whether the scope mem contains no elements.
     * @return True when the active range is empty.
     */
    bool Empty() const {
        return 0 == size_;
    }

    /**
     * @brief Accesses the contiguous element storage.
     * @return Borrowed data pointer invalidated by reallocation or destruction.
     */
    const T* Data() const {
        return data_;
    }

    /**
     * @brief Accesses the element at the supplied index.
     * @param index Zero-based element index.
     * @return Reference to the indexed element, valid until its storage changes.
     */
    const T& operator[](size_t index) const {
        return data_[index];
    }

    /**
     * @brief Accesses the contiguous element storage.
     * @return Borrowed data pointer invalidated by reallocation or destruction.
     */
    T* Data() {
        return data_;
    }

    /**
     * @brief Accesses the element at the supplied index.
     * @param index Zero-based element index.
     * @return Reference to the indexed element, valid until its storage changes.
     */
    T& operator[](size_t index) {
        return data_[index];
    }

    /**
     * @brief Reports the size of the scope mem.
     * @return Current number of elements.
     */
    size_t Size() const {
        return size_;
    }

    /**
     * @brief Copies the from.
     * @param data Underlying values or storage.
     * @param count Number of entries to process.
     */
    void CopyFrom(const T* data, size_t count) {
        Dispose();
        size_t size   = sizeof(T) * count;
        void*  buffer = ::malloc(size);
        ::memcpy(buffer, reinterpret_cast<void*>(const_cast<T*>(data)), size);
        data_ = reinterpret_cast<T*>(buffer);
        size_ = count;
    }

    /**
     * @brief Performs the transfer step for geometry.
     * @param data Underlying values or storage.
     * @param count Number of entries to process.
     */
    void Transfer(const T* data, size_t count) {
        Dispose();
        data_ = const_cast<T*>(data);
        size_ = count;
    }

    /**
     * @brief Performs the dispose step for geometry.
     */
    void Dispose() {
        if (nullptr != data_) {
            ::free(reinterpret_cast<void*>(data_));
            data_ = nullptr;
        }
    }

private:

    /**
     * @brief Backing storage for the current instance.
     */
    T* data_ = nullptr;

    /**
     * @brief Number of active elements.
     */
    size_t size_ = 0;
};

}

#endif
