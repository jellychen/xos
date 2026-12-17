/**
 * @file accumulate-normal.h
 * @brief Accumulate normal for geometry primitives.
 */

#ifndef TS_BASE_MATH_SPATIAL_ACCUMULATE_NORMAL_H
#define TS_BASE_MATH_SPATIAL_ACCUMULATE_NORMAL_H

#include "base/require.h"
#include "base/math/vector.h"

namespace XOS::TS::Math3D {

/**
 * @brief Accumulate normal for geometry.
 */
class AccumulateNormal final {
public:

    /**
     * @brief Initializes the accumulate normal with its default state.
     */
    AccumulateNormal() = default;

    /**
     * @brief Checks whether the accumulate normal contains no elements.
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
     * @param normal Normal direction in model space.
     * @param normalize Flag controlling normalize.
     */
    void Put(const glm::vec3& normal, bool normalize = false);

    /**
     * @brief Completes the current accumulate normal operation.
     */
    void End();

    /**
     * @brief Number of stored elements.
     */
    size_t count_ = 0;

    /**
     * @brief Normal direction in model space.
     */
    glm::vec3 normal_ = glm::vec3(0, 0, 0);
};

}

#endif
