/**
 * @file affine-space.h
 * @brief Affine space for geometry primitives.
 */

#ifndef TS_BASE_MATH_SPATIAL_AFFINE_SPACE_H
#define TS_BASE_MATH_SPATIAL_AFFINE_SPACE_H

#include "base/require.h"
#include "base/math/scalar.h"
#include "base/math/vector.h"
#include "base/math/matrix.h"

namespace XOS::TS::Math3D {

/**
 * @brief Affine space for geometry.
 */
class AffineSpace final {
public:

    /**
     * @brief Initializes the affine space with its default state.
     */
    AffineSpace();

    /**
     * @brief Builds the affine space from the current inputs.
     * @param z Z component.
     */
    void Build(const glm::vec3& z);

    /**
     * @brief Builds the affine space from the current inputs.
     * @param x X component.
     * @param y Y component.
     * @param z Z component.
     */
    void Build(const glm::vec3& x, const glm::vec3& y, const glm::vec3& z);

    /**
     * @brief Retrieves the mat4 local to world of the affine space.
     * @return Borrowed mat4 local to world reference, valid while the underlying storage is
     *     unchanged.
     */
    const glm::mat4& Mat4LocalToWorld() const;

    /**
     * @brief Retrieves the mat4 world to local of the affine space.
     * @return Borrowed mat4 world to local reference, valid while the underlying storage is
     *     unchanged.
     */
    const glm::mat4& Mat4WorldToLocal() const;

private:

    /**
     * @brief Transform in the current coordinate frame.
     */
    glm::mat4 matrix_;

    /**
     * @brief Matrix inverse.
     */
    glm::mat4 matrix_inverse_;
};

}

#endif
