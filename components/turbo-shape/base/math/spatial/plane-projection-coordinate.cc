/**
 * @file plane-projection-coordinate.cc
 * @brief Plane projection coordinate for geometry primitives.
 */

#include "plane-projection-coordinate.h"

namespace XOS::TS::Math3D {

/**
 * @brief Initializes the plane projection coordinate from the supplied parameters.
 * @param dir Direction vector.
 * @param distance Distance in model units.
 */
PlaneProjectionCoordinate::PlaneProjectionCoordinate(const glm::vec3 dir, float distance) {
    Plane plane(dir, distance);
    SetPlane(plane);
}

/**
 * @brief Initializes the plane projection coordinate from the supplied parameters.
 * @param normal Normal direction in model space.
 * @param point Point in model coordinates.
 */
PlaneProjectionCoordinate::PlaneProjectionCoordinate(
    const glm::vec3 normal,
    const glm::vec3 point) {
    Plane plane(normal, point);
    SetPlane(plane);
}

/**
 * @brief Initializes the plane projection coordinate from the supplied parameters.
 * @param plane Reference plane.
 */
PlaneProjectionCoordinate::PlaneProjectionCoordinate(const Plane& plane) {
    SetPlane(plane);
}

/**
 * @brief Assigns the supplied state to this instance.
 * @param other Source instance to copy.
 * @return Reference to the updated instance.
 */
PlaneProjectionCoordinate& PlaneProjectionCoordinate::operator=(
    const PlaneProjectionCoordinate& other) {
    if (this != &other) {
        plane_ = other.plane_;
        m_0_   = other.m_0_;
        m_1_   = other.m_1_;
    }

    return *this;
}

/**
 * @brief Updates the plane.
 * @param plane Reference plane.
 */
void PlaneProjectionCoordinate::SetPlane(const Plane& plane) {
    glm::vec3 p = plane.GetOnePoint();
    glm::vec3 n = plane.GetNormal();
    glm::vec3 x = Math::Normal(n);
    glm::vec3 y = glm::normalize(glm::cross(x, n));
    glm::vec3 z = n;
    m_0_[0][0]  = x[0];
    m_0_[0][1]  = x[1];
    m_0_[0][2]  = x[2];
    m_0_[0][3]  = 0;
    m_0_[1][0]  = y[0];
    m_0_[1][1]  = y[1];
    m_0_[1][2]  = y[2];
    m_0_[1][3]  = 0;
    m_0_[2][0]  = z[0];
    m_0_[2][1]  = z[1];
    m_0_[2][2]  = z[2];
    m_0_[2][3]  = 0;
    m_0_[3][0]  = p[0];
    m_0_[3][1]  = p[1];
    m_0_[3][2]  = p[2];
    m_0_[3][3]  = 1;
    m_1_        = glm::inverse(m_0_);
}

/**
 * @brief Retrieves the plane.
 * @return Borrowed plane reference, valid while the underlying storage is unchanged.
 */
const Plane& PlaneProjectionCoordinate::GetPlane() const {
    return plane_;
}

/**
 * @brief Projects a spatial coordinate into the local plane.
 * @param point Point in model coordinates.
 * @return To2D.
 */
glm::vec2 PlaneProjectionCoordinate::To2D(const glm::vec3& point) const {
    glm::vec4 p = glm::vec4(point, 1.0);
    p           = m_1_ * p;
    p /= p.w;
    return glm::vec2(p);
}

/**
 * @brief Lifts a planar coordinate into model space.
 * @param point Point in model coordinates.
 * @return To3D.
 */
glm::vec3 PlaneProjectionCoordinate::To3D(const glm::vec2& point) const {
    glm::vec4 p = glm::vec4(point, 0.0, 1.0);
    p           = m_0_ * p;
    p /= p.w;
    return glm::vec3(p);
}

}
