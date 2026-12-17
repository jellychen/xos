/**
 * @file small-face-list.h
 * @brief Small face list used by patch builder.
 */

#ifndef TS_SURFACE_OPERATOR_CHAMFER_E_SMALL_FACE_LIST_H
#define TS_SURFACE_OPERATOR_CHAMFER_E_SMALL_FACE_LIST_H

#include "patch-builder.h"
#include "vertex-inset.h"
#include "topology-snapshot.h"

namespace XOS::TS::Surface::Chamfer::E::Detail {

/**
 * @brief Small face list for chamfer editing.
 */
struct SmallFaceList {
    /**
     * @brief Polygon data in face order.
     */
    std::array<Face, 2> faces_{};

    /**
     * @brief Number of active elements.
     */
    size_t size_ = 0;

    /**
     * @brief Checks whether the small face list contains no elements.
     * @return True when the active range is empty.
     */
    bool empty() const {
        return size_ == 0;
    }

    /**
     * @brief Retrieves the front of the small face list.
     * @return Borrowed front reference, valid while the underlying storage is unchanged.
     */
    const Face& front() const {
        return faces_[0];
    }

    /**
     * @brief Returns an iterator to the first element.
     * @return Iterator to the first element.
     */
    const Face* begin() const {
        return faces_.data();
    }

    /**
     * @brief Returns the past-the-end iterator.
     * @return Past-the-end iterator.
     */
    const Face* end() const {
        return faces_.data() + size_;
    }

    /**
     * @brief Appends a new element at the end of the sequence.
     * @param face Face to process.
     */
    void push_back(Face face) {
        if (size_ < faces_.size()) {
            faces_[size_++] = face;
        }
    }
};
}

#endif
