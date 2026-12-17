/**
 * @file ray.cc
 * @brief Ray for geometry primitives.
 */

#include "ray.h"

#include "line-oriented.h"
#include "intersect.h"
#include "lines-closest-point.h"

namespace XOS::TS::Math3D {

/**
 * @brief Initializes the ray from the supplied parameters.
 * @param point Point in model coordinates.
 * @param dir Direction vector.
 */
Ray::Ray(const glm::vec3& point, const glm::vec3& dir) {
    location_ = point;

    /*
     * Normalize the direction of the ray.
     */
    dir_ = glm::normalize(dir);
}

/**
 * @brief Tests the two values for equality.
 * @param other Value to compare with this instance.
 * @return True if the compared values are equal.
 */
bool Ray::operator==(const Ray& other) const {
    if (this == &other) {
        return true;
    }

    return XOS::TS::Base::Equal(location_.x, other.location_.x) &&
           XOS::TS::Base::Equal(location_.y, other.location_.y) &&
           XOS::TS::Base::Equal(location_.z, other.location_.z) &&
           XOS::TS::Base::Equal(dir_.x, other.dir_.x) &&
           XOS::TS::Base::Equal(dir_.y, other.dir_.z) && XOS::TS::Base::Equal(dir_.z, other.dir_.z);
}

/**
 * @brief Tests whether the two values differ.
 * @param other Value to compare with this instance.
 * @return True if the compared values differ.
 */
bool Ray::operator!=(const Ray& other) const {
    return !operator==(other);
}

/**
 * @brief Updates the origin.
 * @param location Location.
 */
void Ray::SetOrigin(const glm::vec3& location) {
    location_ = location;
}

/**
 * @brief Updates the dir.
 * @param dir Direction vector.
 */
void Ray::SetDir(const glm::vec3& dir) {
    dir_ = glm::normalize(dir);
}

/**
 * @brief Updates the origin XYZ.
 * @param x X component.
 * @param y Y component.
 * @param z Z component.
 */
void Ray::SetOriginXYZ(float x, float y, float z) {
    SetOrigin(glm::vec3(x, y, z));
}

/**
 * @brief Updates the dir XYZ.
 * @param x X component.
 * @param y Y component.
 * @param z Z component.
 */
void Ray::SetDirXYZ(float x, float y, float z) {
    SetDir(glm::vec3(x, y, z));
}

/**
 * @brief Retrieves the origin of the ray.
 * @return Borrowed origin reference, valid while the underlying storage is unchanged.
 */
const glm::vec3& Ray::Origin() const {
    return location_;
}

/**
 * @brief Computes the direction of the current geometry.
 * @return Borrowed dir reference, valid while the underlying storage is unchanged.
 */
const glm::vec3& Ray::Dir() const {
    return dir_;
}

/**
 * @brief Retrieves the point.
 * @param t Interpolation or ray parameter.
 * @return Point.
 */
glm::vec3 Ray::GetPoint(float t) const {
    return location_ + t * dir_;
}

/**
 * @brief Retrieves the random point.
 * @return Random point.
 */
glm::vec3 Ray::GetRandomPoint() const {
    std::random_device rd;
    std::mt19937       mt(rd());
    return location_ + fabs((float)mt()) * dir_;
}

/**
 * @brief Tests whether the query point lies on the geometry.
 * @param point Point in model coordinates.
 * @param onlyFront Flag controlling only front.
 * @return True when the ray is point on.
 */
bool Ray::IsPointOn(const glm::vec3& point, bool onlyFront) const {
    return XOS::TS::Base::IsZero(Distance(point, onlyFront));
}

/**
 * @brief Projects a position into the selected coordinate system.
 * @param point Point in model coordinates.
 * @return Point projection.
 */
glm::vec3 Ray::PointProjection(const glm::vec3& point) const {
    return location_ + dir_ * glm::dot(point - location_, dir_);
}

/**
 * @brief Tests whether the ray is front of.
 * @param point Point in model coordinates.
 * @return True when the ray is front of.
 */
bool Ray::IsFrontOf(const glm::vec3& point) const {
    if (Math::Equals(location_, point)) {
        return false;
    }

    /*
     * Otherwise, calculate the dot product of the ray direction and the point and check if it is
     * less than 0.
     */
    return glm::dot(point - location_, dir_);
}

/**
 * @brief Tests whether the ray is parallel.
 * @param vec Vec.
 * @return True when the ray is parallel.
 */
bool Ray::IsParallel(const glm::vec3& vec) const {
    if (XOS::TS::Base::IsZero(vec.x) && XOS::TS::Base::IsZero(vec.y) &&
        XOS::TS::Base::IsZero(vec.z)) {
        return false;
    }

    /*
     * Otherwise, the ray is parallel to the plane if the dot product of the direction vector and
     * the vector is zero.
     */
    return XOS::TS::Base::IsZero(glm::dot(dir_, vec));
}

/**
 * @brief Tests whether the ray is parallel.
 * @param plane Reference plane.
 * @return True when the ray is parallel.
 */
bool Ray::IsParallel(const Plane& plane) const {
    return XOS::TS::Base::IsZero(glm::dot(plane.normal_, dir_));
}

/**
 * @brief Computes the Euclidean distance in model coordinates.
 * @param point Point in model coordinates.
 * @param onlyFront Flag controlling only front.
 * @return Euclidean distance in model units.
 */
float Ray::Distance(const glm::vec3& point, bool onlyFront) const {
    if (Math::Equals(location_, point)) {
        return 0;
    }

    auto d = point - location_;

    if (glm::dot(d, dir_) <= 0) {
        if (onlyFront) {
            return -1;
        } else {
            /*
             * Otherwise, return the distance between the point and the ray.
             */
            return glm::distance(point, location_);
        }
    } else {
        /*
         * Otherwise, calculate the distance between the point and the cross product of the
         * direction vector and the ray.
         */
        return glm::length(glm::cross(d, dir_));
    }
}

/**
 * @brief Computes the intersection for the supplied geometry.
 * @param plane Reference plane.
 * @param point Point in model coordinates.
 * @param strict Flag controlling strict.
 * @return True if an intersection was found.
 */
bool Ray::Intersect(const Plane& plane, glm::vec3* point, bool strict) const {
    if (IsParallel(plane)) {
        return false;
    }

    auto p = plane.normal_ * plane.distance_;
    auto t = (glm::dot(plane.normal_, p) - glm::dot(plane.normal_, location_)) /
             glm::dot(plane.normal_, dir_);

    if (strict && t < 0) {
        return false;
    }

    if (point) {
        *point = (location_ + t * dir_);
    }

    return true;
}

/**
 * @brief Computes the intersection for the supplied geometry.
 * @param triangle Triangle under consideration.
 * @param point Point in model coordinates.
 * @return True if an intersection was found.
 */
bool Ray::Intersect(const Triangle& triangle, glm::vec3* point) const {
    /*
     * Call the intersect method of the ray triangle class.
     */
    return Intersect::RayTriangle(*this, triangle, point);
}

/**
 * @brief Computes the intersection for the supplied geometry.
 * @param box Axis-aligned bounds.
 * @return True if an intersection was found.
 */
bool Ray::Intersect(const AABB::Box& box) const {
    if (box.Contains(location_)) {
        return true;
    }

    /*
     * Compute the intersection of the ray and the box.
     */
    auto tmin = (box.GetMin() - location_) / dir_;
    auto tmax = (box.GetMax() - location_) / dir_;

    /*
     * Compute the minimum and maximum values of t for which the ray intersects the box.
     */
    auto t1 = glm::min(tmin, tmax);
    auto t2 = glm::max(tmin, tmax);

    /*
     * Compute the minimum and maximum values of t for which the ray intersects the box.
     */
    auto near = std::max(std::max(t1.x, t1.y), t1.z);
    auto far  = std::min(std::min(t2.x, t2.y), t2.z);

    return far >= near && near > 0;
}

/**
 * @brief Computes the intersection for the supplied geometry.
 * @param points Points in model coordinates.
 * @param pointsCount Points count.
 * @return True if an intersection was found.
 */
bool Ray::Intersect(const glm::vec3* points, unsigned int pointsCount) const {
    if (nullptr == points || pointsCount < 3) {
        return false;
    }

    RELATIVE r = RELATIVE::Z;

    for (unsigned int i = 0; i < pointsCount; ++i) {
        auto s = i;
        auto e = (i + 1) % pointsCount;

        auto t = CalcRelative(points[s], points[e]);
        if (RELATIVE::Z == t) {
            return true;
        }

        if (RELATIVE::Z != r && r != t) {
            return false;
        } else {
            r = t;
        }
    }

    return true;
}

/**
 * @brief Writes diagnostic data for the current geometry.
 */
void Ray::Dump() const {
    printf(
        "P{%f-%f-%f} D:{%f-%f-%f}\n",
        location_.x,
        location_.y,
        location_.z,
        dir_.x,
        dir_.y,
        dir_.z);
}

/**
 * @brief Calculates the relative.
 * @param a Vector in the active coordinate frame.
 * @param b Vector in the active coordinate frame.
 * @return Relative.
 */
Ray::RELATIVE Ray::CalcRelative(const glm::vec3& a, const glm::vec3& b) const {
    LineOriented x(location_, location_ + dir_);
    LineOriented y(a, b);
    return static_cast<Ray::RELATIVE>(LineOriented::Side(x, y));
}

/**
 * @brief Applies a transformation to the specified geometry.
 * @param matrix Transformation matrix.
 */
void Ray::Transform(const glm::mat4& matrix) {
    /*
     * Transform the origin point.
     */
    auto location = matrix * glm::vec4(location_, 1);

    /*
     * Divide by the w component to get the new location.
     */
    location = location / location.w;

    location_ = glm::vec3(location);

    /*
     * Transform the direction vector.
     */
    dir_ = glm::normalize(glm::vec3(matrix * glm::vec4(dir_, 0.0f)));
}

/**
 * @brief Retrieves the symmetry x of the ray.
 * @return Symmetry x.
 */
Ray Ray::SymmetryX() const {
    auto p0 = location_;
    p0.x *= -1.0f;
    auto p1 = location_ + dir_;
    p1.x *= -1.0f;
    return Ray(p0, glm::normalize(p1 - p0));
}

/**
 * @brief Retrieves the symmetry y of the ray.
 * @return Symmetry y.
 */
Ray Ray::SymmetryY() const {
    auto p0 = location_;
    p0.y *= -1.0f;
    auto p1 = location_ + dir_;
    p1.y *= -1.0f;
    return Ray(p0, glm::normalize(p1 - p0));
}

/**
 * @brief Retrieves the symmetry z of the ray.
 * @return Symmetry z.
 */
Ray Ray::SymmetryZ() const {
    auto p0 = location_;
    p0.z *= -1.0f;
    auto p1 = location_ + dir_;
    p1.z *= -1.0f;
    return Ray(p0, glm::normalize(p1 - p0));
}

}
