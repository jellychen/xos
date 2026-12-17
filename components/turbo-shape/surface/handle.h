/**
 * @file handle.h
 * @brief Index handle with an explicit sentinel for missing connectivity.
 */

#ifndef TS_SURFACE_HANDLE_H
#define TS_SURFACE_HANDLE_H

#include "types.h"

namespace XOS::TS::Surface {

/**
 * @brief Handle for halfedge connectivity.
 */
class Handle {
    friend class Mesh;
    template <class, class>
    friend class ElementIterator;

public:

    /**
     * @brief Initializes the handle from the supplied parameters.
     * @param idx Zero-based index.
     */
    explicit Handle(IndexType idx = kMaxIndex) : idx_(idx) {
    }

    /**
     * @brief Retrieves the index of the handle.
     * @return Zero-based index in the owning container.
     */
    IndexType Index() const {
        return idx_;
    }

    /**
     * @brief Resets the handle state.
     */
    void reset() {
        idx_ = kMaxIndex;
    }

    /**
     * @brief Checks whether the referenced element is valid.
     * @return True if the requested invariants hold.
     */
    bool IsValid() const {
        return idx_ != kMaxIndex;
    }

    /**
     * @brief Tests the two values for equality.
     * @param rhs Right operand of the comparison or arithmetic operation.
     * @return True if the compared values are equal.
     */
    bool operator==(const Handle& rhs) const {
        return idx_ == rhs.idx_;
    }

    /**
     * @brief Tests whether the two values differ.
     * @param rhs Right operand of the comparison or arithmetic operation.
     * @return True if the compared values differ.
     */
    bool operator!=(const Handle& rhs) const {
        return idx_ != rhs.idx_;
    }

    /**
     * @brief Compares values in ascending order.
     * @param rhs Right operand of the comparison or arithmetic operation.
     * @return True if the comparison holds.
     */
    bool operator<(const Handle& rhs) const {
        return idx_ < rhs.idx_;
    }

    /**
     * @brief Compares values in descending order.
     * @param rhs Right operand of the comparison or arithmetic operation.
     * @return True if the comparison holds.
     */
    bool operator>(const Handle& rhs) const {
        return idx_ > rhs.idx_;
    }

    /**
     * @brief Hash for halfedge connectivity.
     */
    struct Hash {
        /**
         * @brief Applies the object to the supplied arguments.
         * @param h Element handle.
         * @return Value produced by the operation.
         */
        inline std::size_t operator()(const Handle& h) const {
            return h.Index();
        }
    };

private:

    /**
     * @brief Stored handle index.
     */
    IndexType idx_ = kMaxIndex;
};

}

#endif
