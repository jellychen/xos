/**
 * @file point-projection.cc
 * @brief Point projection for geometry primitives.
 */

#include "point-projection.h"

namespace XOS::TS::Math3D {

/**
 * @brief Projects a model position into user interface coordinates.
 * @param position Position in model coordinates.
 * @return Computed vec2.
 */
glm::vec2 PointProjection::UIC(const glm::vec3& position) const {
    const glm::vec3 ndc = NDC(position);
    float           x   = (ndc.x + 1.0f) * 0.5f * viewport_.x;
    float           y   = (1.0f - ndc.y) * 0.5f * viewport_.y;
    return glm::vec2(x, y);
}

/**
 * @brief Projects a model position into normalized device coordinates.
 * @param position Position in model coordinates.
 * @param z0 Flag controlling z0.
 * @return Computed vec3.
 */
glm::vec3 PointProjection::NDC(const glm::vec3& position, bool z0) const {
    glm::vec4 v4;
    v4.x   = position.x;
    v4.y   = position.y;
    v4.z   = position.z;
    v4.w   = 1;
    v4     = mvp_ * v4;
    auto x = v4.x / v4.w;
    auto y = v4.y / v4.w;
    auto z = v4.z / v4.w;

    if (z0) {
        z = (z + 1.0f) * 0.5f;
    }

    return glm::vec3(x, y, z);
}

/**
 * @brief Records the model-view-projection transform used for picking.
 * @param matrix Transformation matrix.
 */
void PointProjection::SetMVP(const glm::mat4& matrix) {
    mvp_ = matrix;
}

/**
 * @brief Records the viewport dimensions used for screen-space picking.
 * @param w Fourth component.
 * @param h Height or step length.
 */
void PointProjection::SetViewportSize(float w, float h) {
    viewport_ = glm::vec2(w, h);
}

}
