/**
 * @file picker-polygon.cc
 * @brief Picker polygon for halfedge mesh.
 */

#include "picker-polygon.h"

namespace XOS::TS::Surface {

/**
 * @brief Initializes the picker polygon with its default state.
 */
PickerPolygon::PickerPolygon() {
    vertices_.reserve(256);
}

/**
 * @brief Restores the initial state.
 */
void PickerPolygon::Reset() {
    vertices_.clear();
}

/**
 * @brief Pushes the vertex.
 * @param position Position in model coordinates.
 */
void PickerPolygon::PushVertex(const glm::vec3& position) {
    vertices_.emplace_back(position);
}

/**
 * @brief Computes the squared area without a square root.
 * @param a Vector in the active coordinate frame.
 * @param b Vector in the active coordinate frame.
 * @param c Third operand.
 * @return Squared area.
 */
float PickerPolygon::SquaredArea(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c) const {
    const auto cross = glm::cross(b - a, c - a);
    return cross.x * cross.x + cross.y * cross.y + cross.z * cross.z;
}

/**
 * @brief Computes the intersection for the supplied geometry.
 * @param ray Query ray in model coordinates.
 * @param vertices Vertex data in traversal order.
 * @return True if an intersection was found.
 */
bool PickerPolygon::Intersect(const XOS::TS::Math3D::Ray& ray, const glm::vec3* vertices) {
    auto relative = XOS::TS::Math3D::Ray::RELATIVE::Z;
    for (size_t i = 0; i < 3; ++i) {
        const auto& s = vertices[i];
        const auto& t = vertices[(i + 1) % 3];
        if (XOS::TS::Math::Equals(s, t)) {
            continue;
        }

        auto r = ray.CalcRelative(s, t);
        if (XOS::TS::Math3D::Ray::RELATIVE::Z == r) {
            continue;
        } else {
            if (XOS::TS::Math3D::Ray::RELATIVE::Z == relative) {
                relative = r;
            } else if (relative != r) {
                return false;
            }
        }
    }

    return true;
}

/**
 * @brief Computes the intersection for the supplied geometry.
 * @param ray Query ray in model coordinates.
 * @return True if an intersection was found.
 */
bool PickerPolygon::Intersect(const XOS::TS::Math3D::Ray& ray) {
    const size_t verticesCount = vertices_.size();
    if (verticesCount < 3) {
        return false;
    }

    if (3 == verticesCount) {
        return Intersect(ray, vertices_.data());
    }

    glm::vec3 tris[3];

    if (4 == verticesCount) {
        if (SquaredArea(vertices_[0], vertices_[1], vertices_[2]) +
                SquaredArea(vertices_[0], vertices_[2], vertices_[3]) <
            SquaredArea(vertices_[0], vertices_[1], vertices_[3]) +
                SquaredArea(vertices_[1], vertices_[2], vertices_[3])) {
            tris[0] = vertices_[0];
            tris[1] = vertices_[1];
            tris[2] = vertices_[2];
            if (Intersect(ray, tris)) {
                return true;
            }

            tris[0] = vertices_[0];
            tris[1] = vertices_[2];
            tris[2] = vertices_[3];
            if (Intersect(ray, tris)) {
                return true;
            }
        } else {
            tris[0] = vertices_[0];
            tris[1] = vertices_[1];
            tris[2] = vertices_[3];
            if (Intersect(ray, tris)) {
                return true;
            }

            tris[0] = vertices_[1];
            tris[1] = vertices_[2];
            tris[2] = vertices_[3];
            if (Intersect(ray, tris)) {
                return true;
            }
        }

        return false;
    }

    glm::vec3 normal = glm::vec3(0.0f);
    for (size_t i = 0; i < verticesCount; ++i) {
        const auto& p0 = vertices_[i];
        const auto& p1 = vertices_[(i + 1) % verticesCount];
        normal.x += (p0.y - p1.y) * (p0.z + p1.z);
        normal.y += (p0.z - p1.z) * (p0.x + p1.x);
        normal.z += (p0.x - p1.x) * (p0.y + p1.y);
    }
    normal = glm::normalize(normal);

    auto& polygon = polygon_;
    polygon.clear();
    polygon.reserve(verticesCount);
    auto up        = (glm::abs(normal.z) < 0.9) ? glm::vec3(0, 0, 1) : glm::vec3(0, 1, 0);
    auto tangent   = glm::normalize(cross(up, normal));
    auto bitangent = glm::normalize(cross(normal, tangent));
    for (size_t i = 0; i < verticesCount; ++i) {
        const auto& p0 = vertices_[i];
        const auto  x0 = glm::dot(p0, tangent);
        const auto  y0 = glm::dot(p0, bitangent);
        polygon.emplace_back(glm::vec2(x0, y0));
    }

    const auto triangulated = clipper_.Clip(polygon_);

    const auto trisCount = triangulated.size() / 3;
    for (size_t i = 0; i < trisCount; ++i) {
        tris[0] = vertices_[triangulated[3 * i]];
        tris[1] = vertices_[triangulated[3 * i + 1]];
        tris[2] = vertices_[triangulated[3 * i + 2]];
        if (Intersect(ray, tris)) {
            return true;
        }
    }

    return false;
}

}
