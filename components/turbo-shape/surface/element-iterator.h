/**
 * @file element-iterator.h
 * @brief Bidirectional traversal over live handles without compacting the mesh.
 */

#ifndef TS_SURFACE_ELEMENT_ITERATOR_H
#define TS_SURFACE_ELEMENT_ITERATOR_H

#include "mesh-property.h"

namespace XOS::TS::Surface {

/**
 * @brief Element iterator for halfedge connectivity.
 */
template <class Owner, class Element>
class ElementIterator {
public:

    using value_type        = Element;
    using reference         = Element;
    using pointer           = const Element*;
    using difference_type   = std::ptrdiff_t;
    using iterator_category = std::bidirectional_iterator_tag;

    /**
     * @brief Initializes the element iterator from the supplied parameters.
     * @param start Initial position or index.
     * @param owner Owner or null when omitted.
     */
    ElementIterator(Element start = Element{}, const Owner* owner = nullptr)
        : element_(start), owner_(owner) {
        if (owner_) {
            SkipDeleted(true);
        }
    }

    /**
     * @brief Checks whether the referenced element is valid.
     * @return True if the requested invariants hold.
     */
    [[nodiscard]] bool IsValid() const {
        return owner_ && element_.IsValid();
    }

    /**
     * @brief Dereferences the current iterator position.
     * @return Element at the current iterator position.
     */
    [[nodiscard]] Element operator*() const noexcept {
        return element_;
    }

    /**
     * @brief Tests the two values for equality.
     * @return True if the compared values are equal.
     */
    bool operator==(const ElementIterator&) const = default;

    /**
     * @brief Advances to the next element.
     * @return Iterator after advancing.
     */
    ElementIterator& operator++() {
        ++element_.idx_;
        SkipDeleted(true);
        return *this;
    }

    /**
     * @brief Moves to the previous element.
     * @return Iterator after advancing.
     */
    ElementIterator& operator--() {
        --element_.idx_;
        SkipDeleted(false);
        return *this;
    }

    /**
     * @brief Advances to the next element.
     * @return Iterator state before the update.
     */
    ElementIterator operator++(int) {
        auto copy = *this;
        ++*this;
        return copy;
    }

    /**
     * @brief Moves to the previous element.
     * @return Iterator state before the update.
     */
    ElementIterator operator--(int) {
        auto copy = *this;
        --*this;
        return copy;
    }

private:

    /**
     * @brief Advances past elements marked for deletion.
     * @param forward Flag controlling forward.
     */
    void SkipDeleted(bool forward) {
        assert(owner_);
        if (!owner_->HasGarbage()) {
            return;
        }

        while (owner_->IsValid(element_) && owner_->IsDeleted(element_)) {
            if (forward) {
                ++element_.idx_;
            } else {
                --element_.idx_;
            }
        }
    }

    /**
     * @brief Element.
     */
    Element element_;

    /**
     * @brief Owner of the referenced data.
     */
    const Owner* owner_;
};

}

#endif
