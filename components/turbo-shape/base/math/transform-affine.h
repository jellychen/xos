/**
 * @file transform-affine.h
 * @brief Transform affine for geometry primitives.
 */

#ifndef TS_BASE_MATH_TRANSFORM_AFFINE_H
#define TS_BASE_MATH_TRANSFORM_AFFINE_H

#include "base/require.h"
#include "scalar.h"
#include "matrix.h"

namespace XOS::TS::Math {

/**
 * @brief Transform affine for geometry.
 */
class TransformAffine final {
public:

    /**
     * @brief Initializes the transform affine with its default state.
     */
    TransformAffine() = default;

    /**
     * @brief Retrieves the identity of the transform affine.
     * @return Borrowed identity reference, valid while the underlying storage is unchanged.
     */
    TransformAffine& IDENTITY();

    /**
     * @brief Computes the translate result for geometry.
     * @param x X component.
     * @param y Y component.
     * @param z Z component.
     * @return Borrowed translate reference, valid while the underlying storage is unchanged.
     */
    TransformAffine& Translate(Scalar x, Scalar y, Scalar z);

    /**
     * @brief Computes the scale result for geometry.
     * @param x X component.
     * @param y Y component.
     * @param z Z component.
     * @return Borrowed scale reference, valid while the underlying storage is unchanged.
     */
    TransformAffine& Scale(Scalar x, Scalar y, Scalar z);

    /**
     * @brief Rotates the a.
     * @param a First operand.
     * @param x X component.
     * @param y Y component.
     * @param z Z component.
     * @return Borrowed rotate a reference, valid while the underlying storage is unchanged.
     */
    TransformAffine& RotateA(Scalar a, bool x = false, bool y = false, bool z = false);

    /**
     * @brief Rotates the r.
     * @param r Radius in model units.
     * @param x X component.
     * @param y Y component.
     * @param z Z component.
     * @return Borrowed rotate r reference, valid while the underlying storage is unchanged.
     */
    TransformAffine& RotateR(Scalar r, bool x = false, bool y = false, bool z = false);

    /**
     * @brief Transform in the current coordinate frame.
     */
    glm::mat4 matrix_ = glm::identity<glm::mat4>();
};

}

#endif
