/**
 * @file flat-set.h
 * @brief Ordered unique handles with contiguous iteration for border and seam traversal.
 */

#ifndef TS_BASE_CONTAINERS_FLAT_SET_H
#define TS_BASE_CONTAINERS_FLAT_SET_H

#include <algorithm>
#include <functional>
#include <utility>
#include <vector>

namespace XOS::TS::Base {

/**
 * @brief Stores small ordered selections. Insertion and erasure invalidate later iterators.
 */
template <class T, class Compare = std::less<T>>
class FlatSet final {
public:

    using const_iterator = typename std::vector<T>::const_iterator;
    using iterator       = const_iterator;

    /**
     * @brief Checks whether the flat set contains no elements.
     * @return True when the active range is empty.
     */
    [[nodiscard]] bool empty() const noexcept {
        return items_.empty();
    }

    /**
     * @brief Reports the size of the flat set.
     * @return Current number of elements.
     */
    [[nodiscard]] std::size_t size() const noexcept {
        return items_.size();
    }

    /**
     * @brief Returns an iterator to the first element.
     * @return Iterator to the first element.
     */
    [[nodiscard]] const_iterator begin() const noexcept {
        return items_.cbegin();
    }

    /**
     * @brief Returns the past-the-end iterator.
     * @return Past-the-end iterator.
     */
    [[nodiscard]] const_iterator end() const noexcept {
        return items_.cend();
    }

    /**
     * @brief Removes the stored contents of the flat set.
     */
    void clear() noexcept {
        items_.clear();
    }

    /**
     * @brief Reserves capacity for subsequent insertions.
     * @param count Number of entries to process.
     */
    void reserve(std::size_t count) {
        items_.reserve(count);
    }

    /**
     * @brief Locates the entry matching the specified key.
     * @param value Value to store or compare.
     * @return Computed const iterator.
     */
    [[nodiscard]] const_iterator find(const T& value) const {
        auto it = std::lower_bound(begin(), end(), value, less_);
        return it != end() && !less_(value, *it) ? it : end();
    }

    /**
     * @brief Adds the supplied entry to the container.
     * @param value Value to store or compare.
     * @return Insert.
     */
    std::pair<const_iterator, bool> insert(T value) {
        auto it = std::lower_bound(begin(), end(), value, less_);
        if (it != end() && !less_(value, *it)) {
            return {it, false};
        }

        return {items_.insert(it, std::move(value)), true};
    }

    /**
     * @brief Constructs an element in its destination slot.
     * @return Emplace.
     */
    template <class... Args>
    std::pair<const_iterator, bool> emplace(Args&&... args) {
        return insert(T(std::forward<Args>(args)...));
    }

    /**
     * @brief Removes the requested element from the container.
     * @param value Value to store or compare.
     * @return Erase.
     */
    std::size_t erase(const T& value) {
        auto it = find(value);
        if (it == end()) {
            return 0;
        }
        items_.erase(it);
        return 1;
    }

private:

    /**
     * @brief Less.
     */
    [[no_unique_address]] Compare less_;

    /**
     * @brief Items in storage order.
     */
    std::vector<T> items_;
};
}

#endif
