/**
 * @file plane.h
 * @brief Plane for geometry primitives.
 */

#ifndef TS_BASE_MATH_SPATIAL_PLANE_H
#define TS_BASE_MATH_SPATIAL_PLANE_H

#include "base/require.h"
#include "base/math/matrix.h"

namespace XOS::TS::Math3D {

/**
 * @brief Plane for geometry.
 */
class Plane final {
    friend class Ray;
    friend class Line;

public:

    /**
     * @brief Initializes the plane with its default state.
     */
    Plane() = default;

    /**
     * @brief Initializes the plane from the supplied coordinates.
     * @param p0 First point.
     * @param p1 Second point.
     * @param p2 Third point.
     */
    Plane(const glm::vec3 p0, const glm::vec3 p1, const glm::vec3 p2);

    /**
     * @brief Initializes the plane from the supplied parameters.
     * @param dir Direction vector.
     * @param distance Distance in model units.
     */
    Plane(const glm::vec3 dir, float distance);

    /**
     * @brief Initializes the plane from the supplied parameters.
     * @param normal Normal direction in model space.
     * @param point Point in model coordinates.
     */
    Plane(const glm::vec3 normal, const glm::vec3 point);

    /**
     * @brief Assigns the supplied state to this instance.
     * @param other Source instance to copy.
     * @return Reference to the updated instance.
     */
    Plane& operator=(const Plane& other);

    /**
     * @brief Selects the side used for geometry.
     */
    enum SIDE {
        /**
         * @brief Point on the surface.
         */
        ON,

        /**
         * @brief Points in the previous.
         */
        FRONT,

        /**
         * @brief Point at the back.
         */
        BACK,
    };

    /**
     * @brief Stores the supplied plane value.
     * @param p0 First point.
     * @param p1 Second point.
     * @param p2 Third point.
     */
    void Set(const glm::vec3 p0, const glm::vec3 p1, const glm::vec3 p2);

    /**
     * @brief Stores the supplied plane value.
     * @param dir Direction vector.
     * @param distance Distance in model units.
     */
    void Set(const glm::vec3 dir, float distance);

    /**
     * @brief Stores the supplied plane value.
     * @param normal Normal direction in model space.
     * @param point Point in model coordinates.
     */
    void Set(const glm::vec3 normal, const glm::vec3 point);

    /**
     * @brief Retrieves the point side.
     * @param point Point in model coordinates.
     * @return Point side.
     */
    SIDE GetPointSide(const glm::vec3& point) const;

    /**
     * @brief Measures the distance in model coordinates.
     * @return Distance.
     */
    float GetDistance() const;

    /**
     * @brief Measures the distance in model coordinates.
     * @param point Point in model coordinates.
     * @return Distance.
     */
    float GetDistance(const glm::vec3& point) const;

    /**
     * @brief Retrieves the normal.
     * @return Normal.
     */
    glm::vec3 GetNormal() const;

    /**
     * @brief Tests whether the query point lies on the geometry.
     * @param point Point in model coordinates.
     * @return True when the plane is point on.
     */
    bool IsPointOn(const glm::vec3& point) const;

    /**
     * @brief Tests whether the query point lies on the geometry.
     * @param x X component.
     * @param y Y component.
     * @param z Z component.
     * @return True when the plane is point on.
     */
    bool IsPointOn(float x, float y, float z) const;

    /**
     * @brief Retrieves the one point.
     * @return One point.
     */
    glm::vec3 GetOnePoint() const;

    /**
     * @brief Retrieves the one random point.
     * @return One random point.
     */
    glm::vec3 GetOneRandomPoint() const;

    /**
     * @brief Computes the projection point result for geometry.
     * @param point Point in model coordinates.
     * @return Projection point.
     */
    glm::vec3 ProjectionPoint(const glm::vec3& point) const;

    /**
     * @brief Computes the projection dir result for geometry.
     * @param dir Direction vector.
     * @return Projection dir.
     */
    glm::vec3 ProjectionDir(const glm::vec3& dir) const;

private:

    /**
     * @brief Distance.
     */
    float distance_ = 0;

    /**
     * @brief Normal direction in model space.
     */
    glm::vec3 normal_ = {0, 0, 0};
};

}

#endif
