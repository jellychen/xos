/**
 * @file sphere.cc
 * @brief Sphere for geometry primitives.
 */

#include "sphere.h"

namespace XOS::TS::Math3D {

/**
 * @brief Initializes the sphere from the supplied parameters.
 * @param center Center in model coordinates.
 * @param radius Radius in model units.
 */
Sphere::Sphere(const glm::vec3& center, float radius) {
    Reset(center, radius);
}

/**
 * @brief Computes the center of the geometry.
 * @return Borrowed center reference, valid while the underlying storage is unchanged.
 */
const glm::vec3& Sphere::Center() const {
    return center_;
}

/**
 * @brief Retrieves the radius of the sphere.
 * @return Radius.
 */
float Sphere::Radius() const {
    return radius_;
}

/**
 * @brief Restores the initial state.
 * @param center Center in model coordinates.
 * @param radius Radius in model units.
 * @throws std::invalid_argument Radius must > 0.
 */
void Sphere::Reset(const glm::vec3& center, float radius) {
    if (radius < 0) {
        throw std::invalid_argument("radius must > 0");
    }
    center_ = center;
    radius_ = radius;
}

/**
 * @brief Computes the intersection for the supplied geometry.
 * @param sphere Sphere.
 * @return True if an intersection was found.
 */
bool Sphere::Intersect(const Sphere& sphere) const {
    return radius_ + sphere.radius_ >= glm::distance(center_, sphere.center_);
}

/**
 * @brief Computes the intersection for the supplied geometry.
 * @param box Axis-aligned bounds.
 * @return True if an intersection was found.
 */
bool Sphere::Intersect(const XOS::TS::Math3D::AABB::Box& box) const {
    const auto& min = box.GetMin();
    const auto& max = box.GetMax();
    auto        p   = center_;
    if (p.x > max.x) {
        p.x = max.x;
    }
    if (p.x < min.x) {
        p.x = min.x;
    }
    if (p.y > max.y) {
        p.y = max.y;
    }
    if (p.y < min.y) {
        p.y = min.y;
    }
    if (p.z > max.z) {
        p.z = max.z;
    }
    if (p.z < min.z) {
        p.z = min.z;
    }

    return radius_ >= glm::distance(p, center_);
}

}
