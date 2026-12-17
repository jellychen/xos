/**
 * @file ray.h
 * @brief Ray for geometry primitives.
 */

#ifndef TS_BASE_MATH_SPATIAL_RAY_H
#define TS_BASE_MATH_SPATIAL_RAY_H

#include "base/require.h"
#include "base/math/vector.h"
#include "base/math/matrix.h"
#include "aabb/box.h"
#include "line.h"
#include "plane.h"
#include "triangle.h"

namespace XOS::TS::Math3D {

class Intersect;

/**
 * @brief Ray for geometry.
 */
class Ray {
    friend class Intersect;

public:

    /**
     * @brief Initializes the ray with its default state.
     */
    Ray() = default;

    /**
     * @brief Initializes the ray from the supplied parameters.
     * @param point Point in model coordinates.
     * @param dir Direction vector.
     */
    Ray(const glm::vec3& point, const glm::vec3& dir);

    /**
     * @brief Borrows the current instance without extending its lifetime.
     * @return Non-owning pointer valid for the lifetime of this instance.
     */
    Ray* GetPtr() {
        return this;
    }

    /**
     * @brief Tests the two values for equality.
     * @param other Value to compare with this instance.
     * @return True if the compared values are equal.
     */
    bool operator==(const Ray& other) const;

    /**
     * @brief Tests whether the two values differ.
     * @param other Value to compare with this instance.
     * @return True if the compared values differ.
     */
    bool operator!=(const Ray& other) const;

    /**
     * @brief Updates the origin.
     * @param location Location.
     */
    void SetOrigin(const glm::vec3& location);

    /**
     * @brief Updates the dir.
     * @param dir Direction vector.
     */
    void SetDir(const glm::vec3& dir);

    /**
     * @brief Updates the origin XYZ.
     * @param x X component.
     * @param y Y component.
     * @param z Z component.
     */
    void SetOriginXYZ(float x, float y, float z);

    /**
     * @brief Updates the dir XYZ.
     * @param x X component.
     * @param y Y component.
     * @param z Z component.
     */
    void SetDirXYZ(float x, float y, float z);

    /**
     * @brief Retrieves the origin of the ray.
     * @return Borrowed origin reference, valid while the underlying storage is unchanged.
     */
    const glm::vec3& Origin() const;

    /**
     * @brief Computes the direction of the current geometry.
     * @return Borrowed dir reference, valid while the underlying storage is unchanged.
     */
    const glm::vec3& Dir() const;

    /**
     * @brief Retrieves the point.
     * @param t Interpolation or ray parameter.
     * @return Point.
     */
    glm::vec3 GetPoint(float t) const;

    /**
     * @brief Retrieves the random point.
     * @return Random point.
     */
    glm::vec3 GetRandomPoint() const;

    /**
     * @brief Tests whether the query point lies on the geometry.
     * @param point Point in model coordinates.
     * @param onlyFront Flag controlling only front.
     * @return True when the ray is point on.
     */
    bool IsPointOn(const glm::vec3& point, bool onlyFront = false) const;

    /**
     * @brief Projects a position into the selected coordinate system.
     * @param point Point in model coordinates.
     * @return Point projection.
     */
    glm::vec3 PointProjection(const glm::vec3& point) const;

    /**
     * @brief Tests whether the ray is front of.
     * @param point Point in model coordinates.
     * @return True when the ray is front of.
     */
    bool IsFrontOf(const glm::vec3& point) const;

    /**
     * @brief Tests whether the ray is parallel.
     * @param vec Vec.
     * @return True when the ray is parallel.
     */
    bool IsParallel(const glm::vec3& vec) const;

    /**
     * @brief Tests whether the ray is parallel.
     * @param plane Reference plane.
     * @return True when the ray is parallel.
     */
    bool IsParallel(const Plane& plane) const;

    /**
     * @brief Computes the Euclidean distance in model coordinates.
     * @param point Point in model coordinates.
     * @param onlyFront Flag controlling only front.
     * @return Euclidean distance in model units.
     */
    float Distance(const glm::vec3& point, bool onlyFront = false) const;

    /**
     * @brief Computes the intersection for the supplied geometry.
     * @param plane Reference plane.
     * @param point Point in model coordinates.
     * @param strict Flag controlling strict.
     * @return True if an intersection was found.
     */
    bool Intersect(const Plane& plane, glm::vec3* point, bool strict = true) const;

    /**
     * @brief Computes the intersection for the supplied geometry.
     * @param triangle Triangle under consideration.
     * @param point Point in model coordinates.
     * @return True if an intersection was found.
     */
    bool Intersect(const Triangle& triangle, glm::vec3* point) const;

    /**
     * @brief Computes the intersection for the supplied geometry.
     * @param box Axis-aligned bounds.
     * @return True if an intersection was found.
     */
    bool Intersect(const AABB::Box& box) const;

    /**
     * @brief Computes the intersection for the supplied geometry.
     * @param points Points in model coordinates.
     * @param pointsCount Points count.
     * @return True if an intersection was found.
     */
    bool Intersect(const glm::vec3* points, unsigned int pointsCount) const;

    /**
     * @brief Writes diagnostic data for the current geometry.
     */
    void Dump() const;

    /**
     * @brief Selects the relative used for geometry.
     */
    enum class RELATIVE {
        /**
         * @brief N.
         */
        N = -1,

        /**
         * @brief Z.
         */
        Z = 0,

        /**
         * @brief P.
         */
        P = 1,
    };

    /**
     * @brief Calculates the relative.
     * @param a Vector in the active coordinate frame.
     * @param b Vector in the active coordinate frame.
     * @return Relative.
     */
    RELATIVE CalcRelative(const glm::vec3& a, const glm::vec3& b) const;

    /**
     * @brief Applies a transformation to the specified geometry.
     * @param matrix Transformation matrix.
     */
    void Transform(const glm::mat4& matrix);

    /**
     * @brief Retrieves the symmetry x of the ray.
     * @return Symmetry x.
     */
    Ray SymmetryX() const;

    /**
     * @brief Retrieves the symmetry y of the ray.
     * @return Symmetry y.
     */
    Ray SymmetryY() const;

    /**
     * @brief Retrieves the symmetry z of the ray.
     * @return Symmetry z.
     */
    Ray SymmetryZ() const;

protected:

    /**
     * @brief Dir.
     */
    glm::vec3 dir_ = {1, 0, 0};

    /**
     * @brief Location.
     */
    glm::vec3 location_ = {0, 0, 0};
};

}

#endif
