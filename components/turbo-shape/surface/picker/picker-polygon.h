/**
 * @file picker-polygon.h
 * @brief Picker polygon for halfedge mesh.
 */

#ifndef TS_SURFACE_PICKER_PICKER_POLYGON_H
#define TS_SURFACE_PICKER_PICKER_POLYGON_H

#include "tessellation/ear-clipper.h"
#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "base/math/vector.h"
#include "base/math/spatial/ray.h"

namespace XOS::TS::Surface {

/**
 * @brief Picker polygon for halfedge connectivity.
 */
class PickerPolygon final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Initializes the picker polygon with its default state.
     */
    PickerPolygon();

    /**
     * @brief Restores the initial state.
     */
    void Reset();

    /**
     * @brief Pushes the vertex.
     * @param position Position in model coordinates.
     */
    void PushVertex(const glm::vec3& position);

    /**
     * @brief Computes the intersection for the supplied geometry.
     * @param ray Query ray in model coordinates.
     * @param vertices Vertex data in traversal order.
     * @return True if an intersection was found.
     */
    bool Intersect(const XOS::TS::Math3D::Ray& ray, const glm::vec3* vertices);

    /**
     * @brief Computes the intersection for the supplied geometry.
     * @param ray Query ray in model coordinates.
     * @return True if an intersection was found.
     */
    bool Intersect(const XOS::TS::Math3D::Ray& ray);

private:

    /**
     * @brief Computes the squared area without a square root.
     * @param a Vector in the active coordinate frame.
     * @param b Vector in the active coordinate frame.
     * @param c Third operand.
     * @return Squared area.
     */
    float SquaredArea(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c) const;

    /**
     * @brief Vertex data in storage order.
     */
    std::vector<glm::vec3> vertices_;

    /**
     * @brief Polygon in storage order.
     */
    std::vector<glm::vec2> polygon_;

    /**
     * @brief Clipper.
     */
    XOS::TS::Detail::EarClipper clipper_;
};

}

#endif
