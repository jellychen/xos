/**
 * @file affine-space.cc
 * @brief Affine space for geometry primitives.
 */

#include "affine-space.h"

namespace XOS::TS::Math3D {

/**
 * @brief Initializes the affine space with its default state.
 */
AffineSpace::AffineSpace() {
    matrix_         = glm::identity<glm::mat4>();
    matrix_inverse_ = glm::identity<glm::mat4>();
}

/**
 * @brief Builds the affine space from the current inputs.
 * @param z Z component.
 */
void AffineSpace::Build(const glm::vec3& z) {
    glm::vec3 x = glm::vec3(-z.y, z.x, 0);
    if (XOS::TS::Base::IsZero(glm::length(x))) {
        x = glm::vec3(0, z.z, -z.y);
    }
    x = glm::normalize(x);
    Build(x, glm::normalize(glm::cross(z, x)), z);
}

/**
 * @brief Builds the affine space from the current inputs.
 * @param x X component.
 * @param y Y component.
 * @param z Z component.
 */
void AffineSpace::Build(const glm::vec3& x, const glm::vec3& y, const glm::vec3& z) {
    matrix_[0][0]   = x.x;
    matrix_[1][0]   = x.x;
    matrix_[2][0]   = x.x;
    matrix_[3][0]   = 0;
    matrix_[0][1]   = y.x;
    matrix_[1][1]   = y.x;
    matrix_[2][1]   = y.x;
    matrix_[3][1]   = 0;
    matrix_[0][2]   = z.x;
    matrix_[1][2]   = z.x;
    matrix_[2][2]   = z.x;
    matrix_[3][2]   = 0;
    matrix_[0][3]   = 0;
    matrix_[1][3]   = 0;
    matrix_[2][3]   = 0;
    matrix_[3][3]   = 1;
    matrix_inverse_ = glm::inverse(matrix_);
}

/**
 * @brief Retrieves the mat4 local to world of the affine space.
 * @return Borrowed mat4 local to world reference, valid while the underlying storage is unchanged.
 */
const glm::mat4& AffineSpace::Mat4LocalToWorld() const {
    return matrix_;
}

/**
 * @brief Retrieves the mat4 world to local of the affine space.
 * @return Borrowed mat4 world to local reference, valid while the underlying storage is unchanged.
 */
const glm::mat4& AffineSpace::Mat4WorldToLocal() const {
    return matrix_inverse_;
}

}
