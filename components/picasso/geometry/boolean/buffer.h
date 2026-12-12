/**
 * @file buffer.h
 * @brief Contiguous operation-local scratch storage with signed indexing.
 */

#ifndef XOS_PICASSO_GEOMETRY_BOOLEAN_BUFFER_H
#define XOS_PICASSO_GEOMETRY_BOOLEAN_BUFFER_H

#include <algorithm>
#include <vector>

namespace XOS::Picasso::Detail::Boolean {

/**
 * @brief Growable scratch array with signed indices and contiguous storage.
 */
template <class T>
class Buffer : public std::vector<T> {
    using Base = std::vector<T>;

public:

    /**
     * @brief Reserve space without constructing any elements.
     * @param n Element count.
     */
    explicit Buffer(int n = 0) {
        this->reserve(n);
    }

    /**
     * @brief Count live elements using the graph index type.
     * @return Number of constructed elements.
     */
    int size() const {
        return static_cast<int>(Base::size());
    }

    /**
     * @brief Locate the first element in contiguous scratch storage.
     * @return Borrowed start pointer invalidated by reallocation.
     */
    T* begin() {
        return this->data();
    }

    /**
     * @brief Locate the sentinel immediately past the live elements.
     * @return Non-dereferenceable end pointer.
     */
    T* end() {
        return begin() + size();
    }

    /**
     * @brief Locate the first element in contiguous scratch storage.
     * @return Borrowed start pointer invalidated by reallocation.
     */
    const T* begin() const {
        return this->data();
    }

    /**
     * @brief Locate the sentinel immediately past the live elements.
     * @return Non-dereferenceable end pointer.
     */
    const T* end() const {
        return begin() + size();
    }

    /**
     * @brief Restore the initial state for another input.
     */
    void Reset() {
        this->clear();
    }

    /**
     * @brief Construct an element at the end of the scratch array.
     * @return Reference invalidated by reallocation.
     * @throws std::bad_alloc If scratch or command storage cannot grow.
     */
    T& AppendDefault() {
        return this->emplace_back();
    }

    using Base::push_back;

    /**
     * @brief Reserve a contiguous suffix and optionally copy source elements into it.
     * @return Pointer to the appended range, invalidated by reallocation.
     * @throws std::bad_alloc If scratch or command storage cannot grow.
     */
    T* Append() {
        return &this->emplace_back();
    }

    /**
     * @brief Reserve a contiguous suffix and optionally copy source elements into it.
     * @param n Element count.
     * @param p Optional source array, null for value initialization.
     * @return Pointer to the appended range, invalidated by reallocation.
     * @throws std::bad_alloc If scratch or command storage cannot grow.
     */
    T* Append(int n, const T* p = nullptr) {
        int first = size();
        this->resize(first + n);
        if (p) {
            std::copy_n(p, n, begin() + first);
        }
        return begin() + first;
    }

    /**
     * @brief Discard a suffix without releasing reserved storage.
     * @param n Element count.
     */
    void PopBackN(int n) {
        this->resize(size() - n);
    }

    /**
     * @brief Fill a removed slot with the last element when order is irrelevant.
     * @param i Index to replace with the final element.
     */
    void RemoveShuffle(int i) {
        (*this)[i] = this->back();
        this->pop_back();
    }
};

namespace Storage {
template <class T, bool = false>
using TArray = Buffer<T>;
template <int, class T, bool = false>
using STArray = Buffer<T>;
}

}

#endif
