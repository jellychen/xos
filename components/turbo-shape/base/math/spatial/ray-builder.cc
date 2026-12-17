/**
 * @file ray-builder.cc
 * @brief Ray builder for geometry primitives.
 */

#include "ray-builder.h"

namespace XOS::TS::Math3D {

/**
 * @brief Updates the view.
 * @param matrix Transformation matrix.
 */
void RayBuilder::SetView(const glm::mat4& matrix) {
    v_inverse_ = glm::inverse(matrix);
}

/**
 * @brief Updates the view inverse.
 * @param matrix Transformation matrix.
 */
void RayBuilder::SetViewInverse(const glm::mat4& matrix) {
    v_inverse_ = matrix;
}

/**
 * @brief Updates the projection.
 * @param matrix Transformation matrix.
 */
void RayBuilder::SetProjection(const glm::mat4& matrix) {
    p_inverse_ = glm::inverse(matrix);
}

/**
 * @brief Updates the projection inverse.
 * @param matrix Transformation matrix.
 */
void RayBuilder::SetProjectionInverse(const glm::mat4& matrix) {
    p_inverse_ = matrix;
}

/**
 * @brief Builds the ray builder from the current inputs.
 * @param ndc Ndc.
 * @return Build.
 */
Ray RayBuilder::Build(const glm::vec2& ndc) const {
    auto ndcV30 = glm::vec3(ndc, -1.0f);
    auto ndcV31 = glm::vec3(ndc, +1.0f);
    auto v0     = Math::Transform(v_inverse_, Math::Transform(p_inverse_, ndcV30, true), true);
    auto v1     = Math::Transform(v_inverse_, Math::Transform(p_inverse_, ndcV31, true), true);
    auto n0     = glm::normalize(v1 - v0);
    return Ray(v0, n0);
}

}
