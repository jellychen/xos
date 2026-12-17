/**
 * @file soup-face-iterator.h
 * @brief Soup face iterator for polygon soup.
 */

#ifndef TS_SOUP_SOUP_FACE_ITERATOR_H
#define TS_SOUP_SOUP_FACE_ITERATOR_H

#include "base/require.h"
#include "base/containers/noncopyable-nonheap.h"
#include "base/math/spatial/aabb/box.h"

namespace XOS::TS {

class Soup;

/**
 * @brief Borrows a soup and steps through its polygon ranges.
 */
class SoupFaceIterator final : public XOS::TS::Base::NoncopyableNonheap {
public:

    /**
     * @brief Initializes the soup face iterator from the supplied parameters.
     * @param soup Polygon soup borrowed for the operation.
     */
    SoupFaceIterator(const Soup* soup);

    /**
     * @brief Checks whether the soup face iterator contains no elements.
     * @return True when the active range is empty.
     */
    bool Empty() const;

    /**
     * @brief Reports the number of stored elements.
     * @return Number of stored elements.
     */
    size_t Count() const;

    /**
     * @brief Completes pending work and updates the shared completion state.
     * @return True if the requested operation succeeds.
     */
    bool Finish() const;

    /**
     * @brief Advances the traversal to its next element.
     * @return True if another element is available.
     */
    bool Next();

    /**
     * @brief Resets the cur.
     */
    void ResetCur();

    /**
     * @brief Restores the initial state.
     */
    void Reset();

    /**
     * @brief Retrieves the index of the soup face iterator.
     * @return Zero-based index in the owning container.
     */
    size_t Index() const;

    /**
     * @brief Retrieves the vertices indices buffer offset.
     * @return Vertices indices buffer offset.
     */
    uint32_t GetVerticesIndicesBufferOffset() const;

    /**
     * @brief Retrieves the vertices indices buffer.
     * @return Borrowed pointer to the vertices indices buffer, valid while its owner retains the
     *     storage.
     */
    const uint32_t* GetVerticesIndicesBuffer() const;

    /**
     * @brief Retrieves the vertices count.
     * @return Number of get vertices in the active range.
     */
    uint32_t GetVerticesCount() const;

    /**
     * @brief Measures the area of the supplied geometry.
     * @return Computed float.
     */
    float Area() const;

    /**
     * @brief Calculates the AABB.
     * @return Computed box.
     */
    XOS::TS::Math3D::AABB::Box CalcAABB() const;

private:

    /**
     * @brief Offset from the reference position.
     */
    size_t offset_ = 0;

    /**
     * @brief Index of the face.
     */
    size_t face_index_ = 0;

    /**
     * @brief Polygon soup associated with the current operation.
     */
    const Soup* soup_ = nullptr;
};

}

#endif
