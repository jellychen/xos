/**
 * @file curve-tessellate.h
 * @brief Curve tessellate for geometry primitives.
 */

#ifndef TS_BASE_MATH_SPATIAL_CURVE_TESSELLATE_H
#define TS_BASE_MATH_SPATIAL_CURVE_TESSELLATE_H

#include "base/require.h"
#include "base/math/scalar.h"
#include "base/math/vector.h"
#include "curve-bezier.h"

namespace XOS::TS::Math3D {

/**
 * @brief Curve tessellate for geometry.
 */
class CurveTessellate final {
public:

    /**
     * @brief Initializes the curve tessellate with its default state.
     */
    CurveTessellate() = default;

    /**
     * @brief Provides the ordered control points.
     * @return Borrowed points reference, valid while the underlying storage is unchanged.
     */
    const std::vector<glm::vec3>& Points() const;

    /**
     * @brief Checks whether the curve tessellate contains no elements.
     * @return True when the active range is empty.
     */
    bool Empty() const;

    /**
     * @brief Discards the current contents.
     */
    void Clear();

    /**
     * @brief Generates triangles for the supplied polygon boundary.
     * @param bezier Bezier.
     * @param tolerance Maximum accepted geometric error.
     * @param maxLevel Max level.
     */
    void Tessellate(const CurveBezier& bezier, float tolerance = 0.25, size_t maxLevel = 10);

private:

    /**
     * @brief Pushes the point.
     * @param point Point in model coordinates.
     */
    void PushPoint(const glm::vec3& point);

    /**
     * @brief Performs the inner tesselate step for geometry.
     * @param bezier Bezier.
     * @param level Refinement or hierarchy level.
     */
    void InnerTesselate(const CurveBezier& bezier, size_t level);

    /**
     * @brief Maximum level.
     */
    size_t max_level_ = 10;

    /**
     * @brief Tolerance.
     */
    float tolerance_ = 0.25;

    /**
     * @brief Point coordinates in model space.
     */
    std::vector<glm::vec3> points_;
};

}

#endif
