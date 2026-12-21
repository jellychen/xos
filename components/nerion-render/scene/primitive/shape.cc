/**
 * @file shape.cc
 * @brief Planar shape geometry with support for concave contours and holes.
 */

#include "shape.h"
#include "planar-contours.h"
#include "surface.h"

#include <utility>

namespace XOS::Nerion {

/**
 * @brief Fill a validated planar polygon, leaving its holes empty.
 * @param contour Exterior polygon in XY coordinates.
 * @param holes Interior polygons in either winding order.
 * @return Indexed geometry facing +Z, with position-derived top-down UVs.
 */
static Geometry BuildShape(
    std::span<const Vec2>              contour,
    std::span<const std::vector<Vec2>> holes) {
    const auto          polygon = Detail::LoadContours(contour, holes);
    std::vector<Vertex> vertices;
    vertices.reserve(polygon.points_.size());
    for (const auto p : polygon.points_) {
        // Planar texture coordinates use local position, with V flipped for uploaded images.
        vertices.push_back({
            Detail::ToCoordinate({p, 0}
            ), Detail::Uv(p.x, 1 - p.y), {0, 0, 1}
        });
    }
    auto shape = Geometry(std::move(vertices), Detail::TriangulateContours(polygon));
    shape.AddGroup(0, shape.DrawElementCount());
    return shape;
}

/**
 * @brief Fill the built-in triangular contour.
 * @return A triangle with a position-derived planar UV mapping.
 */
static Geometry BuildShape() {
    constexpr std::array<Vec2, 3> kContour{
        {{0, 0.5f}, {-0.5f, -0.5f}, {0.5f, -0.5f}}
    };
    return BuildShape(kContour, {});
}

/**
 * @brief Fill a validated planar polygon, leaving its holes empty.
 * @param contour Exterior polygon in XY coordinates.
 * @param holes Interior polygons in either winding order.
 */
ShapeGeometry::ShapeGeometry(
    std::span<const Vec2>              contour,
    std::span<const std::vector<Vec2>> holes)
    : Geometry(BuildShape(contour, holes)) {
}

/**
 * @brief Fill a validated planar polygon, leaving its holes empty.
 * @param contour Exterior polygon in XY coordinates.
 * @param holes Interior polygons in either winding order.
 * @return Indexed geometry facing +Z, with position-derived top-down UVs.
 */
std::shared_ptr<const Geometry> Geometry::Shape(
    std::span<const Vec2>              contour,
    std::span<const std::vector<Vec2>> holes) {
    return std::make_shared<const ShapeGeometry>(contour, holes);
}

/**
 * @brief Fill the built-in triangular contour.
 */
ShapeGeometry::ShapeGeometry() : Geometry(BuildShape()) {
}

/**
 * @brief Fill the built-in triangular contour.
 * @return A triangle with a position-derived planar UV mapping.
 */
std::shared_ptr<const Geometry> Geometry::Shape() {
    return std::make_shared<const ShapeGeometry>();
}

}  // namespace XOS::Nerion
