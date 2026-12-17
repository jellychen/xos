/**
 * @file quaternion.cc
 * @brief Quaternion for geometry primitives.
 */

#include "quaternion.h"

namespace XOS::TS::Math {

/**
 * @brief Computes the make result for geometry.
 * @param x X component.
 * @param y Y component.
 * @param z Z component.
 * @param w Fourth component.
 * @return Computed quat.
 */
Quat Quat::Make(Scalar x, Scalar y, Scalar z, Scalar w) {
    Quat quat;
    quat.quat_ = glm::quat(w, x, y, z);
    return quat;
}

/**
 * @brief Stores the supplied quat value.
 * @param x X component.
 * @param y Y component.
 * @param z Z component.
 * @param w Fourth component.
 */
void Quat::Set(Scalar x, Scalar y, Scalar z, Scalar w) {
    quat_ = glm::quat(w, x, y, z);
}

/**
 * @brief Performs the from step for geometry.
 * @param matrix Transformation matrix.
 */
void Quat::From(const glm::mat4& matrix) {
    /*
     * Convert the matrix to a quaternion.
     */
    quat_ = glm::quat_cast(matrix);
}

/**
 * @brief Converts the input to mat4.
 * @return Computed mat4.
 */
glm::mat4 Quat::ToMat4() const {
    return glm::mat4_cast(quat_);
}

/**
 * @brief Interpolates directions along a spherical arc.
 * @param other Instance to copy or compare.
 * @param factor Factor.
 * @return Slerp.
 */
Quat Quat::Slerp(const Quat& other, float factor) const {
    Quat quat;
    quat.quat_ = glm::slerp(quat_, other.quat_, factor);
    return quat;
}

}
