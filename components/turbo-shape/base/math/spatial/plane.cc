/**
 * @file plane.cc
 * @brief Plane for geometry primitives.
 */

#include "plane.h"

namespace XOS::TS::Math3D {

/**
 * @brief Initializes the plane from the supplied coordinates.
 * @param p0 First point.
 * @param p1 Second point.
 * @param p2 Third point.
 */
Plane::Plane(const glm::vec3 p0, const glm::vec3 p1, const glm::vec3 p2) {
    Set(p0, p1, p2);
}

/**
 * @brief Initializes the plane from the supplied parameters.
 * @param dir Direction vector.
 * @param distance Distance in model units.
 */
Plane::Plane(const glm::vec3 dir, float distance) {
    Set(dir, distance);
}

/**
 * @brief Initializes the plane from the supplied parameters.
 * @param normal Normal direction in model space.
 * @param point Point in model coordinates.
 */
Plane::Plane(const glm::vec3 normal, const glm::vec3 point) {
    Set(normal, point);
}

/**
 * @brief Assigns the supplied state to this instance.
 * @param other Source instance to copy.
 * @return Reference to the updated instance.
 */
Plane& Plane::operator=(const Plane& other) {
    if (this != &other) {
        distance_ = other.distance_;
        normal_   = other.normal_;
    }

    return *this;
}

/**
 * @brief Stores the supplied plane value.
 * @param p0 First point.
 * @param p1 Second point.
 * @param p2 Third point.
 */
void Plane::Set(const glm::vec3 p0, const glm::vec3 p1, const glm::vec3 p2) {
    auto p1MP0 = p1 - p0;

    auto p2MP1 = p2 - p1;
    normal_    = glm::normalize(glm::cross(p1MP0, p2MP1));

    distance_ = glm::dot(p1, normal_);
}

/**
 * @brief Stores the supplied plane value.
 * @param dir Direction vector.
 * @param distance Distance in model units.
 */
void Plane::Set(const glm::vec3 dir, float distance) {
    auto length = glm::length(dir);

    assert(!XOS::TS::Base::IsZero(length));

    /*
     * Normalize the direction.
     */
    normal_ = dir / length;

    /*
     * Normalize the distance.
     */
    distance_ = distance / length;
}

/**
 * @brief Stores the supplied plane value.
 * @param normal Normal direction in model space.
 * @param point Point in model coordinates.
 */
void Plane::Set(const glm::vec3 normal, const glm::vec3 point) {
    /*
     * Normalize the normal vector.
     */
    normal_ = glm::normalize(normal);

    distance_ = glm::dot(point, normal_);
}

/**
 * @brief Retrieves the point side.
 * @param point Point in model coordinates.
 * @return Point side.
 */
Plane::SIDE Plane::GetPointSide(const glm::vec3& point) const {
    auto distance = GetDistance(point);

    if (XOS::TS::Base::IsZero(distance)) {
        return ON;
    } else if (distance > 0) {
        return FRONT;
    } else if (distance < 0) {
        return BACK;
    }

    assert(false);

    return {};
}

/**
 * @brief Measures the distance in model coordinates.
 * @return Distance.
 */
float Plane::GetDistance() const {
    return distance_;
}

/**
 * @brief Measures the distance in model coordinates.
 * @param point Point in model coordinates.
 * @return Distance.
 */
float Plane::GetDistance(const glm::vec3& point) const {
    return glm::dot(point, normal_) - distance_;
}

/**
 * @brief Retrieves the normal.
 * @return Normal.
 */
glm::vec3 Plane::GetNormal() const {
    return normal_;
}

/**
 * @brief Tests whether the query point lies on the geometry.
 * @param point Point in model coordinates.
 * @return True when the plane is point on.
 */
bool Plane::IsPointOn(const glm::vec3& point) const {
    return XOS::TS::Base::IsZero(GetDistance(point));
}

/**
 * @brief Tests whether the query point lies on the geometry.
 * @param x X component.
 * @param y Y component.
 * @param z Z component.
 * @return True when the plane is point on.
 */
bool Plane::IsPointOn(float x, float y, float z) const {
    return IsPointOn(glm::vec3(x, y, z));
}

/**
 * @brief Retrieves the one point.
 * @return One point.
 */
glm::vec3 Plane::GetOnePoint() const {
    return normal_ * distance_;
}

/**
 * @brief Retrieves the one random point.
 * @return One random point.
 */
glm::vec3 Plane::GetOneRandomPoint() const {
    std::random_device rd;
    std::mt19937       mt(rd());
    glm::vec3          point;
    point.x = fmod((float)mt() / 100.f, 10000);
    point.y = fmod((float)mt() / 100.f, 10000);
    point.z = fmod((float)mt() / 100.f, 10000);
    return ProjectionPoint(point);
}

/**
 * @brief Computes the projection point result for geometry.
 * @param point Point in model coordinates.
 * @return Projection point.
 */
glm::vec3 Plane::ProjectionPoint(const glm::vec3& point) const {
    return point - (glm::dot(point, normal_) - distance_) * normal_;
}

/**
 * @brief Computes the projection dir result for geometry.
 * @param dir Direction vector.
 * @return Projection dir.
 */
glm::vec3 Plane::ProjectionDir(const glm::vec3& dir) const {
    /*
     * Project the direction vector onto the plane.
     */
    return ProjectionPoint(dir) - ProjectionPoint(glm::vec3(0, 0, 0));
}

}
