/**
 * @file element-range.h
 * @brief Borrows the half-open traversal bounds for one mesh domain.
 */

#ifndef TS_SURFACE_ELEMENT_RANGE_H
#define TS_SURFACE_ELEMENT_RANGE_H

#include "element-iterator.h"

namespace XOS::TS::Surface {

/**
 * @brief Element range for halfedge connectivity.
 */
template <class Iterator>
class ElementRange {
public:

    /**
     * @brief Initializes the element range from the supplied parameters.
     * @param first First element or initial index.
     * @param last Last element or range boundary.
     */
    ElementRange(Iterator first, Iterator last) : first_(first), last_(last) {
    }

    /**
     * @brief Returns an iterator to the first element.
     * @return Iterator to the first element.
     */
    [[nodiscard]] Iterator begin() const {
        return first_;
    }

    /**
     * @brief Returns the past-the-end iterator.
     * @return Past-the-end iterator.
     */
    [[nodiscard]] Iterator end() const {
        return last_;
    }

private:

    /**
     * @brief First.
     */
    Iterator first_;

    /**
     * @brief Last.
     */
    Iterator last_;
};

}

#endif
