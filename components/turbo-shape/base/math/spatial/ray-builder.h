/**
 * @file ray-builder.h
 * @brief Ray builder for geometry primitives.
 */

#ifndef TS_BASE_MATH_SPATIAL_RAY_BUILDER_H
#define TS_BASE_MATH_SPATIAL_RAY_BUILDER_H

#include "base/require.h"
#include "base/math/vector.h"
#include "base/math/matrix.h"
#include "ray.h"

namespace XOS::TS::Math3D {

/**
 * @brief Ray builder for geometry.
 */
class RayBuilder final {
public:

    /**
     * @brief Initializes the ray builder with its default state.
     */
    RayBuilder() = default;

    /**
     * @brief Updates the view.
     * @param matrix Transformation matrix.
     */
    void SetView(const glm::mat4& matrix);

    /**
     * @brief Updates the view inverse.
     * @param matrix Transformation matrix.
     */
    void SetViewInverse(const glm::mat4& matrix);

    /**
     * @brief Updates the projection.
     * @param matrix Transformation matrix.
     */
    void SetProjection(const glm::mat4& matrix);

    /**
     * @brief Updates the projection inverse.
     * @param matrix Transformation matrix.
     */
    void SetProjectionInverse(const glm::mat4& matrix);

    /**
     * @brief Builds the ray builder from the current inputs.
     * @param ndc Ndc.
     * @return Build.
     */
    Ray Build(const glm::vec2& ndc) const;

private:

    /**
     * @brief V inverse.
     */
    glm::mat4 v_inverse_ = glm::identity<glm::mat4>();

    /**
     * @brief P inverse.
     */
    glm::mat4 p_inverse_ = glm::identity<glm::mat4>();
};

}

#endif
