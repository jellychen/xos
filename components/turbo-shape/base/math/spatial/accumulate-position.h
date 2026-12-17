/**
 * @file accumulate-position.h
 * @brief Accumulate position for geometry primitives.
 */

#ifndef TS_BASE_MATH_SPATIAL_ACCUMULATE_POSITION_H
#define TS_BASE_MATH_SPATIAL_ACCUMULATE_POSITION_H

#include "base/require.h"
#include "base/math/vector.h"

namespace XOS::TS::Math3D {

/**
 * @brief Accumulate position for geometry.
 */
class AccumulatePosition final {
public:

    /**
     * @brief Initializes the accumulate position with its default state.
     */
    AccumulatePosition() = default;

    /**
     * @brief Checks whether the accumulate position contains no elements.
     * @return True when the active range is empty.
     */
    bool Empty() const;

    /**
     * @brief Accesses the contiguous element storage.
     * @return Borrowed data reference, valid while the underlying storage is unchanged.
     */
    const glm::vec3& Data() const;

    /**
     * @brief Returns an iterator to the first element.
     */
    void Begin();

    /**
     * @brief Stores the supplied entry for later retrieval.
     * @param position Position in model coordinates.
     */
    void Put(const glm::vec3& position);

    /**
     * @brief Completes the current accumulate position operation.
     */
    void End();

    /**
     * @brief Number of stored elements.
     */
    size_t count_ = 0;

    /**
     * @brief Position in model coordinates.
     */
    glm::vec3 position_ = glm::vec3(0, 0, 0);
};

}

#endif
