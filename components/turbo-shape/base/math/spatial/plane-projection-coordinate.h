/**
 * @file plane-projection-coordinate.h
 * @brief Plane projection coordinate for geometry primitives.
 */

#ifndef TS_BASE_MATH_SPATIAL_PLANE_PROJECTION_COORDINATE_H
#define TS_BASE_MATH_SPATIAL_PLANE_PROJECTION_COORDINATE_H

#include "base/require.h"
#include "base/math/vector.h"
#include "base/math/matrix.h"
#include "plane.h"

namespace XOS::TS::Math3D {

/**
 * @brief Plane projection coordinate for geometry.
 */
class PlaneProjectionCoordinate final {
public:

    /**
     * @brief Initializes the plane projection coordinate with its default state.
     */
    PlaneProjectionCoordinate() = default;

    /**
     * @brief Initializes the plane projection coordinate from the supplied parameters.
     * @param dir Direction vector.
     * @param distance Distance in model units.
     */
    PlaneProjectionCoordinate(const glm::vec3 dir, float distance);

    /**
     * @brief Initializes the plane projection coordinate from the supplied parameters.
     * @param normal Normal direction in model space.
     * @param point Point in model coordinates.
     */
    PlaneProjectionCoordinate(const glm::vec3 normal, const glm::vec3 point);

    /**
     * @brief Initializes the plane projection coordinate from the supplied parameters.
     * @param plane Reference plane.
     */
    PlaneProjectionCoordinate(const Plane& plane);

    /**
     * @brief Assigns the supplied state to this instance.
     * @param other Source instance to copy.
     * @return Reference to the updated instance.
     */
    PlaneProjectionCoordinate& operator=(const PlaneProjectionCoordinate& other);

    /**
     * @brief Updates the plane.
     * @param plane Reference plane.
     */
    void SetPlane(const Plane& plane);

    /**
     * @brief Retrieves the plane.
     * @return Borrowed plane reference, valid while the underlying storage is unchanged.
     */
    const Plane& GetPlane() const;

    /**
     * @brief Projects a spatial coordinate into the local plane.
     * @param point Point in model coordinates.
     * @return To2D.
     */
    glm::vec2 To2D(const glm::vec3& point) const;

    /**
     * @brief Lifts a planar coordinate into model space.
     * @param point Point in model coordinates.
     * @return To3D.
     */
    glm::vec3 To3D(const glm::vec2& point) const;

private:

    /**
     * @brief Plane.
     */
    Plane plane_;

    /**
     * @brief M 0.
     */
    glm::mat4 m_0_ = glm::identity<glm::mat4>();

    /**
     * @brief M 1.
     */
    glm::mat4 m_1_ = glm::identity<glm::mat4>();
};

}

#endif
