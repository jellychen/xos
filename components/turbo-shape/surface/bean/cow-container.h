/**
 * @file cow-container.h
 * @brief Shares contiguous property arrays until the first write after a snapshot.
 */

#ifndef TS_SURFACE_BEAN_COW_CONTAINER_H
#define TS_SURFACE_BEAN_COW_CONTAINER_H

#include "cow-accessor.h"
#include "cow-shared-ptr.h"

#include <utility>
#include <vector>

namespace XOS::TS::Surface {

/**
 * @brief Stores a vector in a shared allocation and isolates all mutable references.
 * @details A snapshot borrows the original allocation until a write. Iterators are read-only
 * and remain valid until the corresponding allocation is released or resized.
 */
template <class T>
class CowContainer {
    using Array = std::vector<T>;

public:

    using iterator               = typename Array::iterator;
    using const_iterator         = typename Array::const_iterator;
    using const_reverse_iterator = typename Array::const_reverse_iterator;
    using reference              = typename Array::reference;
    using const_reference        = typename Array::const_reference;

    /**
     * @brief Initializes the COW container with its default state.
     */
    CowContainer() = default;

    /**
     * @brief Releases the resources held by this COW container.
     */
    virtual ~CowContainer() = default;

    /**
     * @brief Initializes the COW container with its default state.
     */
    CowContainer(const CowContainer&) = default;

    /**
     * @brief Assigns the supplied state to this instance.
     * @return Reference to the updated instance.
     */
    CowContainer& operator=(const CowContainer&) = default;

    /**
     * @brief Transfers the COW container state from another instance.
     * @param other Instance whose contents can be moved.
     */
    CowContainer(CowContainer&& other) noexcept : data_(std::move(other.data_)) {
    }

    /**
     * @brief Replaces the current state by moving from the source instance.
     * @param other Source instance whose state is moved.
     * @return Reference to the updated instance.
     */
    CowContainer& operator=(CowContainer&& other) noexcept = default;

    /**
     * @brief Checks whether the COW container contains no elements.
     * @return True when the active range is empty.
     */
    [[nodiscard]] bool empty() const noexcept {
        return GetData().empty();
    }

    /**
     * @brief Reports the size of the COW container.
     * @return Current number of elements.
     */
    [[nodiscard]] size_t size() const noexcept {
        return GetData().size();
    }

    /**
     * @brief Reports the number of elements that fit without reallocation.
     * @return Maximum number of elements before another allocation is needed.
     */
    [[nodiscard]] size_t capacity() const noexcept {
        return GetData().capacity();
    }

    /**
     * @brief Reserves capacity for subsequent insertions.
     * @param n Number of elements.
     */
    void reserve(size_t n) {
        if (n > capacity()) {
            Mutable().reserve(n);
        }
    }

    /**
     * @brief Changes the number of stored elements.
     * @param n Number of elements.
     */
    void resize(size_t n) {
        if (size() != n) {
            Mutable().resize(n);
        }
    }

    /**
     * @brief Changes the number of stored elements.
     * @param n Number of elements.
     * @param value Value to store or compare.
     */
    void resize(size_t n, const T& value) {
        if (size() != n) {
            Mutable().resize(n, value);
        }
    }

    /**
     * @brief Removes the stored contents of the COW container.
     */
    void clear() {
        if (!empty()) {
            Mutable().clear();
        }
    }

    /**
     * @brief Requests release of unused capacity.
     */
    void shrink_to_fit() {
        if (capacity() > size()) {
            Mutable().shrink_to_fit();
        }
    }

    /**
     * @brief Appends a new element at the end of the sequence.
     */
    void push_back() {
        Mutable().emplace_back();
    }

    /**
     * @brief Appends a new element at the end of the sequence.
     * @param value Value to store or compare.
     */
    void push_back(const T& value) {
        Mutable().push_back(value);
    }

    /**
     * @brief Acquires a writable reference to the selected entry.
     * @param index Zero-based element index.
     * @return Value produced by the operation.
     */
    reference operator()(size_t index, bool = false) {
        return at(index);
    }

    /**
     * @brief Accesses the element at the requested position.
     * @param index Zero-based element index.
     * @return Value at the specified index.
     */
    const_reference at(size_t index) const {
        return GetData().at(index);
    }

    /**
     * @brief Accesses the element at the requested position.
     * @param index Zero-based element index.
     * @return Value at the specified index.
     */
    reference at(size_t index) {
        GetData().at(index);
        return Mutable()[index];
    }

    /**
     * @brief Accesses the element at the supplied index.
     * @param index Zero-based element index.
     * @return Value at the specified index.
     */
    const_reference operator[](size_t index) const {
        return at(index);
    }

    /**
     * @brief Accesses the element at the supplied index.
     * @param index Zero-based element index.
     * @return Value at the specified index.
     */
    reference operator[](size_t index) {
        return at(index);
    }

    /**
     * @brief Exchanges the requested elements or storage.
     * @param left Left.
     * @param right Right.
     */
    void swap(size_t left, size_t right) {
        if (Ref(left) == Ref(right)) {
            return;
        }
        auto& values = Mutable();
        std::iter_swap(values.begin() + left, values.begin() + right);
    }

    /**
     * @brief Removes the indexed item.
     * @param index Zero-based element index.
     */
    void RemoveIndexedItem(size_t index) {
        GetData().at(index);
        auto& values = Mutable();
        values.erase(values.begin() + index);
    }

    /**
     * @brief Returns an iterator to the first element.
     * @return Iterator to the first element.
     */
    const_iterator begin() const noexcept {
        return GetData().begin();
    }

    /**
     * @brief Returns the past-the-end iterator.
     * @return Past-the-end iterator.
     */
    const_iterator end() const noexcept {
        return GetData().end();
    }

    /**
     * @brief Retrieves the rbegin of the COW container.
     * @return Reverse iterator starting at the last element.
     */
    const_reverse_iterator rbegin() const noexcept {
        return GetData().rbegin();
    }

    /**
     * @brief Retrieves the rend of the COW container.
     * @return Past-the-end reverse iterator.
     */
    const_reverse_iterator rend() const noexcept {
        return GetData().rend();
    }

    /**
     * @brief Retrieves the data.
     * @return Borrowed data reference, valid while the underlying storage is unchanged.
     */
    const Array& GetData() const noexcept {
        static const Array kEmpty;
        return data_ ? *data_.Get() : kEmpty;
    }

    /**
     * @brief Detaches the affected page before exposing a writable element.
     */
    void NotifyValueWillChanged(...) {
        Mutable();
    }

    /**
     * @brief Borrows an element without requesting mutable storage.
     * @param index Zero-based element index.
     * @return Value at the specified index.
     */
    const_reference Ref(size_t index) const {
        return at(index);
    }

    /**
     * @brief Skips unchanged assignments and detaches shared storage only when the value changes.
     * @param index Zero-based element index.
     * @param value Value to store or compare.
     */
    void Set(size_t index, const T& value) {
        if (Ref(index) != value) {
            Mutable()[index] = value;
        }
    }

    /**
     * @brief Creates an accessor that retains the logical slot across page detachment.
     * @param index Zero-based element index.
     * @return Non-owning accessor valid only while the container and index remain valid.
     */
    CowIndexedAccessor<CowContainer, T> Access(size_t index) {
        return {this, index};
    }

private:

    /**
     * @brief Retrieves the mutable of the COW container.
     * @return Borrowed mutable reference, valid while the underlying storage is unchanged.
     */
    Array& Mutable() {
        if (!data_) {
            data_ = CowSharedPtr<Array>::MakeDefault();
        }

        return *data_.Get();
    }

    /**
     * @brief Backing storage for the current instance.
     */
    CowSharedPtr<Array> data_;
};

}

#endif
