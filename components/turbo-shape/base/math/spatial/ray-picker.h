/**
 * @file ray-picker.h
 * @brief Ray picker for geometry primitives.
 */

#ifndef TS_BASE_MATH_SPATIAL_RAY_PICKER_H
#define TS_BASE_MATH_SPATIAL_RAY_PICKER_H

#include "base/require.h"
#include "ray.h"
#include "point.h"
#include "line-segment.h"
#include "triangle.h"

namespace XOS::TS::Math3D {

/**
 * @brief Ray picker for geometry.
 */
class RayPicker final {
public:

    /**
     * @brief Initializes the ray picker from the supplied parameters.
     * @param ray Query ray in model coordinates.
     */
    RayPicker(const Ray& ray = {});

    /**
     * @brief Retrieves the ray.
     * @return Borrowed ray reference, valid while the underlying storage is unchanged.
     */
    const Ray& GetRay() const;

    /**
     * @brief Restores the initial state.
     * @param ray Query ray in model coordinates.
     */
    void Reset(const Ray& ray);

    /**
     * @brief Tests the picking ray against the supplied geometry.
     * @param tri Tri.
     * @param distance Distance in model units.
     * @param point Point in model coordinates.
     * @return True on success, false if the input or operation is invalid.
     */
    bool Try(const Triangle& tri, float* distance, glm::vec3* point) const;

    /**
     * @brief Tests the picking ray against the supplied geometry.
     * @param a Vector in the active coordinate frame.
     * @param b Vector in the active coordinate frame.
     * @param c Third operand.
     * @param distance Distance in model units.
     * @param point Point in model coordinates.
     * @return True on success, false if the input or operation is invalid.
     */
    bool Try(
        const glm::vec3& a,
        const glm::vec3& b,
        const glm::vec3& c,
        float*           distance,
        glm::vec3*       point) const;

    /**
     * @brief Tests the picking ray against the supplied geometry.
     * @param point Point in model coordinates.
     * @param distance Distance in model units.
     * @param tolerant Maximum accepted distance in model units.
     * @return True on success, false if the input or operation is invalid.
     */
    bool Try(const glm::vec3& point, float* distance, float tolerant = 0) const;

    /**
     * @brief Tests the picking ray against the supplied geometry.
     * @param ls Line segment used for this operation.
     * @param distance Distance in model units.
     * @param pointOnRay Point on ray.
     * @param pointOnSegment Point on segment.
     * @return True on success, false if the input or operation is invalid.
     */
    bool Try(
        const LineSegment& ls,
        float*             distance,
        glm::vec3*         pointOnRay,
        glm::vec3*         pointOnSegment) const;

    /**
     * @brief Tests the picking ray against the supplied geometry.
     * @param center Center in model coordinates.
     * @param radius Radius in model units.
     * @param distance Distance in model units.
     * @param position Position in model coordinates.
     * @param normal Normal direction in model space.
     * @return True on success, false if the input or operation is invalid.
     */
    bool Try(
        const glm::vec3& center,
        float            radius,
        float*           distance,
        glm::vec3*       position,
        glm::vec3*       normal) const;

private:

    /**
     * @brief Ray.
     */
    Ray ray_;
};

}

#endif
