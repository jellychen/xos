/**
 * @file cylinder.cc
 * @brief Tapered cylinder sides and independent flat caps with separate material groups.
 */

#include "cylinder.h"
#include "cone.h"
#include "surface.h"

#include <glm/geometric.hpp>

#include <utility>

namespace XOS::Nerion {
namespace {

/**
 * @brief Append the face of a cylinder cap with its own normal and planar UVs.
 * @param vertices Destination vertex array.
 * @param indices Destination triangle indices.
 * @param radius Positive cap radius.
 * @param elevation Y coordinate of the cap.
 * @param segments Number of angular wedges.
 * @param start Angle of the first perimeter point.
 * @param length Positive sweep around Y.
 * @param top True to make the cap face +Y.
 */
void AppendCap(
    std::vector<Vertex>&        vertices,
    std::vector<std::uint32_t>& indices,
    float                       radius,
    float                       elevation,
    unsigned                    segments,
    double                      start,
    double                      length,
    bool                        top) {
    const int  sign = top ? 1 : -1;
    const Vec3 normal{0, static_cast<float>(sign), 0};
    const auto center = static_cast<std::uint32_t>(vertices.size());
    vertices.push_back({
        {0, elevation, 0},
        {0.5f, 0.5f},
        normal
    });
    // Reuse the center because planar mapping has the same UV in every wedge.
    for (unsigned point = 0; point <= segments; ++point) {
        const auto angle  = Detail::SweepAngle(start, length, point, segments);
        const auto sine   = std::sin(angle);
        const auto cosine = std::cos(angle);
        vertices.push_back(
            {Detail::ToCoordinate({radius * sine, elevation, radius * cosine}),
             Detail::Uv(0.5 + 0.5 * cosine, 0.5 - 0.5 * sine * sign),
             normal});
    }
    for (unsigned point = 0; point < segments; ++point) {
        const auto a = center + 1 + point;
        // Reverse the perimeter on the lower cap to keep the triangles facing outside.
        indices.insert(indices.end(), {center, a + unsigned(!top), a + unsigned(top)});
    }
}

}  // namespace

/**
 * @brief Build a cylindrical or conical shell with optional independent flat caps.
 * @param radiusTop Radius at +Y, or zero for an apex.
 * @param radiusBottom Radius at -Y, or zero for an apex.
 * @param height Positive length along Y.
 * @param radialSegments Number of angular cells.
 * @param heightSegments Number of longitudinal cells.
 * @param openEnded True to omit caps.
 * @param start First angle around Y.
 * @param length Positive angular sweep.
 * @return Indexed geometry with groups for every emitted shell or cap.
 */
static Geometry BuildCylinder(
    float    radiusTop,
    float    radiusBottom,
    float    height,
    unsigned radialSegments,
    unsigned heightSegments,
    bool     openEnded,
    double   start,
    double   length) {
    Detail::ValidateSweep(start, length);
    if (!(radiusTop >= 0 && radiusBottom >= 0) || !std::isfinite(radiusTop) ||
        !std::isfinite(radiusBottom) || (radiusTop == 0 && radiusBottom == 0) ||
        !Detail::Positive(height) || radialSegments < 3 || heightSegments == 0) {
        throw std::invalid_argument("Cylinder dimensions or segment counts are invalid");
    }

    const bool                 top    = !openEnded && radiusTop > 0;
    const bool                 bottom = !openEnded && radiusBottom > 0;
    std::vector<Vertex>        vertices;
    std::vector<std::uint32_t> indices;
    indices.reserve(
        Detail::CheckedElements(
            radialSegments,
            2 * std::uint64_t{heightSegments} + unsigned(top) + unsigned(bottom),
            3));
    const auto stride = radialSegments + 1;
    vertices.reserve(
        Detail::CheckedElements(
            stride, std::uint64_t{heightSegments} + 1 + unsigned(top) + unsigned(bottom)) +
        unsigned(top) + unsigned(bottom));
    const auto slope = (double(radiusBottom) - radiusTop) / height;
    for (unsigned row = 0; row <= heightSegments; ++row) {
        // V increases toward the lower profile while the radius interpolates from the top.
        const auto v      = double(row) / heightSegments;
        const auto radius = std::lerp(double(radiusTop), double(radiusBottom), v);
        for (unsigned point = 0; point <= radialSegments; ++point) {
            const auto angle  = Detail::SweepAngle(start, length, point, radialSegments);
            const auto sine   = std::sin(angle);
            const auto cosine = std::cos(angle);
            vertices.push_back(
                {Detail::ToCoordinate({radius * sine, height * (0.5 - v), radius * cosine}),
                 Detail::Uv(double(point) / radialSegments, v),
                 Detail::ToCoordinate(glm::normalize(glm::dvec3{sine, slope, cosine}))});
        }
    }
    // Omit degenerate triangles at a zero-radius end, keeping the corresponding wedge UVs.
    for (unsigned row = 0; row < heightSegments; ++row) {
        for (unsigned point = 0; point < radialSegments; ++point) {
            const auto a = row * stride + point;
            const auto d = a + stride;
            if (row != 0 || radiusTop != 0) {
                indices.insert(indices.end(), {a, d, a + 1});
            }
            if (row + 1 != heightSegments || radiusBottom != 0) {
                indices.insert(indices.end(), {d, d + 1, a + 1});
            }
        }
    }
    const auto sideEnd = static_cast<std::uint32_t>(indices.size());
    if (top) {
        AppendCap(vertices, indices, radiusTop, 0.5f * height, radialSegments, start, length, true);
    }
    const auto topEnd = static_cast<std::uint32_t>(indices.size());
    if (bottom) {
        AppendCap(
            vertices, indices, radiusBottom, -0.5f * height, radialSegments, start, length, false);
    }
    const auto end    = static_cast<std::uint32_t>(indices.size());
    auto       result = Geometry(std::move(vertices), std::move(indices));
    result.AddGroup(0, sideEnd, 0);
    if (top) {
        result.AddGroup(sideEnd, topEnd - sideEnd, 1);
    }
    if (bottom) {
        result.AddGroup(topEnd, end - topEnd, 2);
    }
    return result;
}

/**
 * @brief Use the tapered cylinder tessellation to make a cone with a single apex.
 * @param radius Positive radius of the base.
 * @param height Positive full height.
 * @param radialSegments Number of angular cells.
 * @param heightSegments Number of longitudinal cells.
 * @param openEnded True to omit the bottom cap.
 * @param start First angle around Y.
 * @param length Positive angular sweep.
 * @return Indexed cone suitable for Mesh.
 */
static Geometry BuildCone(
    float    radius,
    float    height,
    unsigned radialSegments,
    unsigned heightSegments,
    bool     openEnded,
    double   start,
    double   length) {
    return BuildCylinder(
        0, radius, height, radialSegments, heightSegments, openEnded, start, length);
}

/**
 * @brief Build a cylindrical or conical shell with optional independent flat caps.
 * @param radiusTop Radius at +Y, or zero for an apex.
 * @param radiusBottom Radius at -Y, or zero for an apex.
 * @param height Positive length along Y.
 * @param radialSegments Number of angular cells.
 * @param heightSegments Number of longitudinal cells.
 * @param openEnded True to omit caps.
 * @param start First angle around Y.
 * @param length Positive angular sweep.
 */
CylinderGeometry::CylinderGeometry(
    float    radiusTop,
    float    radiusBottom,
    float    height,
    unsigned radialSegments,
    unsigned heightSegments,
    bool     openEnded,
    double   start,
    double   length)
    : Geometry(BuildCylinder(
          radiusTop,
          radiusBottom,
          height,
          radialSegments,
          heightSegments,
          openEnded,
          start,
          length)) {
}

/**
 * @brief Build a cylindrical or conical shell with optional independent flat caps.
 * @param radiusTop Radius at +Y, or zero for an apex.
 * @param radiusBottom Radius at -Y, or zero for an apex.
 * @param height Positive length along Y.
 * @param radialSegments Number of angular cells.
 * @param heightSegments Number of longitudinal cells.
 * @param openEnded True to omit caps.
 * @param start First angle around Y.
 * @param length Positive angular sweep.
 * @return Indexed geometry with groups for every emitted shell or cap.
 */
std::shared_ptr<const Geometry> Geometry::Cylinder(
    float    radiusTop,
    float    radiusBottom,
    float    height,
    unsigned radialSegments,
    unsigned heightSegments,
    bool     openEnded,
    double   start,
    double   length) {
    return std::make_shared<const CylinderGeometry>(
        radiusTop, radiusBottom, height, radialSegments, heightSegments, openEnded, start, length);
}

/**
 * @brief Use the tapered cylinder tessellation to make a cone with a single apex.
 * @param radius Positive radius of the base.
 * @param height Positive full height.
 * @param radialSegments Number of angular cells.
 * @param heightSegments Number of longitudinal cells.
 * @param openEnded True to omit the bottom cap.
 * @param start First angle around Y.
 * @param length Positive angular sweep.
 */
ConeGeometry::ConeGeometry(
    float    radius,
    float    height,
    unsigned radialSegments,
    unsigned heightSegments,
    bool     openEnded,
    double   start,
    double   length)
    : Geometry(
          BuildCone(radius, height, radialSegments, heightSegments, openEnded, start, length)) {
}

/**
 * @brief Use the tapered cylinder tessellation to make a cone with a single apex.
 * @param radius Positive radius of the base.
 * @param height Positive full height.
 * @param radialSegments Number of angular cells.
 * @param heightSegments Number of longitudinal cells.
 * @param openEnded True to omit the bottom cap.
 * @param start First angle around Y.
 * @param length Positive angular sweep.
 * @return Indexed cone suitable for Mesh.
 */
std::shared_ptr<const Geometry> Geometry::Cone(
    float    radius,
    float    height,
    unsigned radialSegments,
    unsigned heightSegments,
    bool     openEnded,
    double   start,
    double   length) {
    return std::make_shared<const ConeGeometry>(
        radius, height, radialSegments, heightSegments, openEnded, start, length);
}

}  // namespace XOS::Nerion
