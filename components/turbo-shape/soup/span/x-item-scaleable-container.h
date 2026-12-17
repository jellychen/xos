/**
 * @file x-item-scaleable-container.h
 * @brief X item scaleable container for polygon soup.
 */

#ifndef TS_SOUP_SPAN_X_ITEM_SCALEABLE_CONTAINER_H
#define TS_SOUP_SPAN_X_ITEM_SCALEABLE_CONTAINER_H

#include "base/require.h"
#include "base/containers/bits.h"
#include "x-item.h"
#include "x-item-container.h"

namespace XOS::TS::Span {

/**
 * @brief X scaleable container for polygon soup.
 */
template <class T>
class XScaleableContainer {
public:

    /**
     * @brief Initializes the x scaleable container from the supplied parameters.
     * @param capacity Number of elements to accommodate.
     */
    XScaleableContainer(size_t capacity = 0) {
        Reserve(capacity);
    }

    /**
     * @brief Transfers the x scaleable container state from another instance.
     * @param other Instance whose contents can be moved.
     */
    XScaleableContainer(XScaleableContainer&& other) {
        operator=(std::move(other));
    }

    /**
     * @brief Replaces the current state by moving from the source instance.
     * @param other Source instance whose state is moved.
     * @return Reference to the updated instance.
     */
    XScaleableContainer& operator=(XScaleableContainer&& other) {
        Clear();

        arr_            = other.arr_;
        count_          = other.count_;
        capacity_       = other.capacity_;
        other.arr_      = nullptr;
        other.count_    = 0;
        other.capacity_ = 0;

        return *this;
    }

    /**
     * @brief Releases the resources held by this x scaleable container.
     */
    ~XScaleableContainer() {
        Clear();
    }

    /**
     * @brief Checks whether the x scaleable container contains no elements.
     * @return True when the active range is empty.
     */
    bool Empty() const {
        return 0 == count_;
    }

    /**
     * @brief Retrieves the capacity of the x scaleable container.
     * @return Capacity.
     */
    size_t Capacity() const {
        return capacity_;
    }

    /**
     * @brief Reports the number of stored elements.
     * @return Number of stored elements.
     */
    size_t Count() const {
        return count_;
    }

    /**
     * @brief Reserves capacity for subsequent insertions.
     * @param size Number of elements.
     */
    void Reserve(size_t size) {
        if (size <= capacity_) {
            return;
        }

        /*
         * Publish the new capacity only after allocation succeeds. A failed
         * growth must not allow a later writer past the old allocation.
         */
        auto next = std::make_unique_for_overwrite<T[]>(size);
        if (count_) {
            std::copy_n(arr_, count_, next.get());
        }
        delete[] arr_;
        arr_      = next.release();
        capacity_ = size;
    }

    /**
     * @brief Publishes values written into reserved slots by a completed batch.
     * @param count Number of initialized elements at the front of the allocation.
     * @throws std::length_error If the range exceeds reserved storage.
     */
    void CommitWritten(size_t count) {
        if (count > capacity_) {
            throw std::length_error("Written range exceeds reserved soup storage");
        }
        count_ = count;
    }

    /**
     * @brief Clears the active range while retaining its allocated capacity.
     */
    void ClearWithoutFreeMem() {
        count_ = 0;
    }

    /**
     * @brief Discards the current contents.
     */
    void Clear() {
        if (nullptr != arr_) {
            delete[] arr_;
        }
        arr_      = nullptr;
        count_    = 0;
        capacity_ = 0;
    }

    /**
     * @brief Retrieves the bytes addr of the x scaleable container.
     * @return Borrowed pointer to the bytes addr, valid while its owner retains the storage.
     */
    const void* BytesAddr() const {
        return reinterpret_cast<void*>(arr_);
    }

    /**
     * @brief Retrieves the bytes addr of the x scaleable container.
     * @return Borrowed pointer to the bytes addr, valid while its owner retains the storage.
     */
    void* BytesAddr() {
        return reinterpret_cast<void*>(arr_);
    }

    /**
     * @brief Accesses the contiguous element storage.
     * @return Borrowed data pointer invalidated by reallocation or destruction.
     */
    const T* Data() const {
        return arr_;
    }

    /**
     * @brief Accesses the contiguous element storage.
     * @return Borrowed data pointer invalidated by reallocation or destruction.
     */
    T* Data() {
        return arr_;
    }

    /**
     * @brief Accesses the element at the requested position.
     * @param index Zero-based element index.
     * @return Reference to the indexed element, valid until its storage changes.
     */
    const T& At(size_t index) const {
        return arr_[index];
    }

    /**
     * @brief Accesses the element at the requested position.
     * @param index Zero-based element index.
     * @return Reference to the indexed element, valid until its storage changes.
     */
    T& At(size_t index) {
        return arr_[index];
    }

    /**
     * @brief Accesses the element at the supplied index.
     * @param index Zero-based element index.
     * @return Reference to the indexed element, valid until its storage changes.
     */
    const T& operator[](size_t index) const {
        return arr_[index];
    }

    /**
     * @brief Accesses the element at the supplied index.
     * @param index Zero-based element index.
     * @return Reference to the indexed element, valid until its storage changes.
     */
    T& operator[](size_t index) {
        return arr_[index];
    }

    /**
     * @brief Appends the supplied value to the active collection.
     */
    void Push() {
        CapacityGuarantee(count_ + 1);
        count_++;
    }

    /**
     * @brief Appends the supplied value to the active collection.
     * @param data Underlying values or storage.
     */
    void Push(const T& data) {
        CapacityGuarantee(count_ + 1);
        arr_[count_] = data;
        count_++;
    }

    /**
     * @brief Appends the supplied value to the active collection.
     * @param arr Arr.
     * @param count Number of entries to process.
     */
    void Push(const T* arr, size_t count) {
        if (nullptr == arr || 0 == count) {
            return;
        }
        CapacityGuarantee(count_ + count);
        std::memcpy((void*)(arr_ + count_), (void*)arr, sizeof(T) * count);
        count_ = count_ + count;
    }

    /**
     * @brief Retrieves the back of the x scaleable container.
     * @return Borrowed back reference, valid while the underlying storage is unchanged.
     */
    T& Back() {
        assert(count_ > 0);
        return arr_[count_ - 1];
    }

    /**
     * @brief Retrieves the back of the x scaleable container.
     * @return Borrowed back reference, valid while the underlying storage is unchanged.
     */
    const T& Back() const {
        assert(count_ > 0);
        return arr_[count_ - 1];
    }

    /**
     * @brief Transfers the backing storage and relinquishes ownership at the source.
     * @return Borrowed pointer to the transfer ownership, valid while its owner retains the
     *     storage.
     */
    T* TransferOwnership() {
        auto ownership = arr_;
        arr_           = nullptr;
        count_         = 0;
        capacity_      = 0;
        return ownership;
    }

    /**
     * @brief Moves the owned buffer into the destination.
     * @param container Backing storage.
     */
    void TransferOwnershipTo(XContainer<T>& container) {
        container.SetBuffer((void*)arr_, count_ * sizeof(T), false);
        arr_      = nullptr;
        count_    = 0;
        capacity_ = 0;
    }

    /**
     * @brief Moves the owned buffer into the destination.
     * @param container Backing storage.
     */
    void TransferOwnershipTo(XScaleableContainer<T>& container) {
        container.Clear();
        container.arr_      = arr_;
        container.count_    = count_;
        container.capacity_ = capacity_;
        arr_                = nullptr;
        count_              = 0;
        capacity_           = 0;
    }

private:

    /**
     * @brief Grows the backing storage to fit the requested element count.
     * @param count Number of entries to process.
     */
    void CapacityGuarantee(size_t count) {
        if (count <= capacity_) {
            return;
        }

        const auto capacity = Base::BitFit2Pow(count);
        Reserve(std::max<size_t>({16, count, capacity}));
    }

    /**
     * @brief Pointer to the arr.
     */
    T* arr_ = nullptr;

    /**
     * @brief Number of stored elements, Number of allocated element slots.
     */
    size_t count_ = 0, capacity_ = 0;
};

}

#endif
