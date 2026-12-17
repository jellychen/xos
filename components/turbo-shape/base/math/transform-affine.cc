/**
 * @file transform-affine.cc
 * @brief Transform affine for geometry primitives.
 */

#include "transform-affine.h"

namespace XOS::TS::Math {

/**
 * @brief Retrieves the identity of the transform affine.
 * @return Borrowed identity reference, valid while the underlying storage is unchanged.
 */
TransformAffine& TransformAffine::IDENTITY() {
    matrix_ = glm::identity<glm::mat4>();
    return *this;
}

/**
 * @brief Computes the translate result for geometry.
 * @param x X component.
 * @param y Y component.
 * @param z Z component.
 * @return Borrowed translate reference, valid while the underlying storage is unchanged.
 */
TransformAffine& TransformAffine::Translate(Scalar x, Scalar y, Scalar z) {
    matrix_ = glm::translate(matrix_, glm::vec3(x, y, z));
    return *this;
}

/**
 * @brief Computes the scale result for geometry.
 * @param x X component.
 * @param y Y component.
 * @param z Z component.
 * @return Borrowed scale reference, valid while the underlying storage is unchanged.
 */
TransformAffine& TransformAffine::Scale(Scalar x, Scalar y, Scalar z) {
    matrix_ = glm::scale(matrix_, glm::vec3(x, y, z));
    return *this;
}

/**
 * @brief Rotates the a.
 * @param a First operand.
 * @param x X component.
 * @param y Y component.
 * @param z Z component.
 * @return Borrowed rotate a reference, valid while the underlying storage is unchanged.
 */
TransformAffine& TransformAffine::RotateA(Scalar a, bool x, bool y, bool z) {
    return RotateR(glm::radians(a), x, y, z);
}

/**
 * @brief Rotates the r.
 * @param r Radius in model units.
 * @param x X component.
 * @param y Y component.
 * @param z Z component.
 * @return Borrowed rotate r reference, valid while the underlying storage is unchanged.
 */
TransformAffine& TransformAffine::RotateR(Scalar r, bool x, bool y, bool z) {
    glm::vec3 t;
    t.x     = x ? 1.0f : 0.0f;
    t.y     = y ? 1.0f : 0.0f;
    t.z     = z ? 1.0f : 0.0f;
    matrix_ = glm::rotate(matrix_, r, t);
    return *this;
}

}
