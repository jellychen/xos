/**
 * @file point-projection.h
 * @brief Point projection for geometry primitives.
 */

#ifndef TS_BASE_MATH_SPATIAL_POINT_PROJECTION_H
#define TS_BASE_MATH_SPATIAL_POINT_PROJECTION_H

#include "base/require.h"
#include "base/math/scalar.h"
#include "base/math/vector.h"
#include "base/math/matrix.h"

namespace XOS::TS::Math3D {

/**
 * @brief Point projection for geometry.
 */
class PointProjection {
public:

    /**
     * @brief Initializes the point projection with its default state.
     */
    PointProjection() = default;

    /**
     * @brief Projects a model position into user interface coordinates.
     * @param position Position in model coordinates.
     * @return Computed vec2.
     */
    glm::vec2 UIC(const glm::vec3& position) const;

    /**
     * @brief Projects a model position into normalized device coordinates.
     * @param position Position in model coordinates.
     * @param z0 Flag controlling z0.
     * @return Computed vec3.
     */
    glm::vec3 NDC(const glm::vec3& position, bool z0 = false) const;

    /**
     * @brief Records the model-view-projection transform used for picking.
     * @param matrix Transformation matrix.
     */
    void SetMVP(const glm::mat4& matrix);

    /**
     * @brief Records the viewport dimensions used for screen-space picking.
     * @param w Fourth component.
     * @param h Height or step length.
     */
    void SetViewportSize(float w, float h);

    /**
     * @brief Records the viewport dimensions used for screen-space picking.
     * @param viewport Viewport bounds in pixels.
     */
    void SetViewportSize(const glm::vec2& viewport) {
        SetViewportSize(viewport.x, viewport.y);
    }

protected:

    /**
     * @brief MVP.
     */
    glm::mat4 mvp_ = glm::mat4(1.0f);

    /**
     * @brief Viewport.
     */
    glm::vec2 viewport_ = {100, 100};
};

}

#endif
