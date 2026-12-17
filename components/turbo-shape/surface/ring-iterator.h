/**
 * @file ring-iterator.h
 * @brief Cyclic traversal of face perimeters and vertex neighborhoods.
 */

#ifndef TS_SURFACE_RING_ITERATOR_H
#define TS_SURFACE_RING_ITERATOR_H

#include "mesh-property.h"

namespace XOS::TS::Surface {

/**
 * @brief Ring iterator for halfedge connectivity.
 */
template <class Owner, class Center, class Element>
class RingIterator {
public:

    using value_type        = Element;
    using reference         = Element;
    using pointer           = const Element*;
    using difference_type   = std::ptrdiff_t;
    using iterator_category = std::bidirectional_iterator_tag;

    /**
     * @brief Initializes the ring iterator from the supplied parameters.
     * @param owner Owner or null when omitted.
     * @param center Center in model coordinates.
     */
    RingIterator(const Owner* owner = nullptr, Center center = Center{}) : owner_(owner) {
        if (!owner_) {
            return;
        }
        current_ = owner_->GetHalfedge(center);
        if constexpr (std::is_same_v<Element, Face>) {
            if (current_.IsValid() && owner_->IsBoundary(current_)) {
                Advance(true);
            }
        }
    }

    /**
     * @brief Tests the two values for equality.
     * @param rhs Right operand of the comparison or arithmetic operation.
     * @return True if the compared values are equal.
     */
    bool operator==(const RingIterator& rhs) const {
        return owner_ == rhs.owner_ && active_ && current_ == rhs.current_;
    }

    /**
     * @brief Advances to the next element.
     * @return Iterator after advancing.
     */
    RingIterator& operator++() {
        Advance(true);
        active_ = true;
        return *this;
    }

    /**
     * @brief Moves to the previous element.
     * @return Iterator after advancing.
     */
    RingIterator& operator--() {
        Advance(false);
        return *this;
    }

    /**
     * @brief Advances to the next element.
     * @return Iterator state before the update.
     */
    RingIterator operator++(int) {
        auto copy = *this;
        ++*this;
        return copy;
    }

    /**
     * @brief Moves to the previous element.
     * @return Iterator state before the update.
     */
    RingIterator operator--(int) {
        auto copy = *this;
        --*this;
        return copy;
    }

    /**
     * @brief Dereferences the current iterator position.
     * @return Element at the current iterator position.
     */
    [[nodiscard]] Element operator*() const {
        if constexpr (std::is_same_v<Element, Vertex>) {
            return owner_->ToVertex(current_);
        } else if constexpr (std::is_same_v<Element, Face>) {
            return owner_->GetFace(current_);
        } else if constexpr (std::is_same_v<Element, Edge>) {
            return owner_->GetEdge(current_);
        } else {
            return current_;
        }
    }

    /**
     * @brief Checks whether the handle refers to a valid value.
     * @return True for a valid handle.
     */
    operator bool() const {
        return current_.IsValid();
    }

    /**
     * @brief Retrieves the halfedge.
     * @return Handle of the requested halfedge.
     */
    [[nodiscard]] Halfedge GetHalfedge() const {
        return current_;
    }

    /**
     * @brief Returns an iterator to the first element.
     * @return Iterator to the first element.
     */
    RingIterator& begin() {
        active_ = !current_.IsValid();
        return *this;
    }

    /**
     * @brief Returns the past-the-end iterator.
     * @return Past-the-end iterator.
     */
    RingIterator& end() {
        active_ = true;
        return *this;
    }

private:

    /**
     * @brief Rotates at a vertex or walks the perimeter of a face.
     * @param forward Selects counterclockwise or clockwise order.
     * @details A vertex incident only to loose edges has no face ring. Stop at the
     * first repeated halfedge to avoid looping forever on such a vertex.
     */
    void Advance(bool forward) {
        const auto start = current_;
        do {
            if constexpr (std::is_same_v<Center, Face>) {
                current_ =
                    forward ? owner_->NextHalfedge(current_) : owner_->PrevHalfedge(current_);
            } else {
                current_ = forward ? owner_->CcwRotatedHalfedge(current_)
                                   : owner_->CwRotatedHalfedge(current_);
            }
            if constexpr (!std::is_same_v<Element, Face>) {
                return;
            }
            if (!owner_->IsBoundary(current_)) {
                return;
            }
        } while (current_ != start);
        current_ = Halfedge{};
    }

    /**
     * @brief Owner of the referenced data.
     */
    const Owner* owner_;

    /**
     * @brief Current.
     */
    Halfedge current_;

    /**
     * @brief Flag controlling active.
     */
    bool active_ = true;
};

}

#endif
