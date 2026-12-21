/**
 * @file torus.cc
 * @brief Indexed toroidal patches with independently editable UV seams.
 */

#include "torus.h"
#include "surface.h"

#include <utility>

namespace XOS::Nerion {

/**
 * @brief Build a torus patch by sweeping a circular section around the Z axis.
 * @param radius Radius of the sweep.
 * @param tubeRadius Radius of the cross section.
 * @param radialSegments Cells around the tube.
 * @param tubularSegments Cells around the arc.
 * @param arc Sweep angle from local +X.
 * @param thetaStart First angle of the cross section.
 * @param thetaLength Sweep angle of the cross section.
 * @return Indexed geometry with analytic surface normals.
 */
static Geometry BuildTorus(
    float    radius,
    float    tubeRadius,
    unsigned radialSegments,
    unsigned tubularSegments,
    double   arc,
    double   thetaStart,
    double   thetaLength) {
    Detail::ValidateSweep(0, arc);
    Detail::ValidateSweep(thetaStart, thetaLength);
    if (!Detail::Positive(radius) || !Detail::Positive(tubeRadius) ||
        double(radius) + tubeRadius > std::numeric_limits<float>::max() || radialSegments < 3 ||
        tubularSegments < 3) {
        throw std::invalid_argument("Torus dimensions or segment counts are invalid");
    }
    std::vector<Vertex>        vertices;
    std::vector<std::uint32_t> indices;
    indices.reserve(Detail::CheckedElements(radialSegments, tubularSegments, 6));
    const auto stride = tubularSegments + 1;
    vertices.reserve(Detail::CheckedElements(stride, std::uint64_t{radialSegments} + 1));

    for (unsigned row = 0; row <= radialSegments; ++row) {
        const auto section      = Detail::SweepAngle(thetaStart, thetaLength, row, radialSegments);
        const auto radialNormal = std::cos(section);
        const auto verticalNormal = std::sin(section);
        const auto distance       = radius + tubeRadius * radialNormal;
        // Each longitudinal row lies on a circle around the main axis.
        for (unsigned point = 0; point <= tubularSegments; ++point) {
            const auto angle = Detail::SweepAngle(0, arc, point, tubularSegments);
            const auto x     = std::cos(angle);
            const auto y     = std::sin(angle);
            vertices.push_back(
                {Detail::ToCoordinate({distance * x, distance * y, tubeRadius * verticalNormal}),
                 Detail::Uv(double(point) / tubularSegments, 1.0 - double(row) / radialSegments),
                 Detail::ToCoordinate({radialNormal * x, radialNormal * y, verticalNormal})});
        }
    }
    // Follow the reference's lower-left to upper-right triangulation of each wrapped cell.
    for (unsigned row = 0; row < radialSegments; ++row) {
        for (unsigned point = 0; point < tubularSegments; ++point) {
            const auto b = row * stride + point;
            const auto a = b + stride;
            indices.insert(indices.end(), {a, b, a + 1, b, b + 1, a + 1});
        }
    }
    return Geometry(std::move(vertices), std::move(indices));
}

/**
 * @brief Build a torus patch by sweeping a circular section around the Z axis.
 * @param radius Radius of the sweep.
 * @param tubeRadius Radius of the cross section.
 * @param radialSegments Cells around the tube.
 * @param tubularSegments Cells around the arc.
 * @param arc Sweep angle from local +X.
 * @param thetaStart First angle of the cross section.
 * @param thetaLength Sweep angle of the cross section.
 */
TorusGeometry::TorusGeometry(
    float    radius,
    float    tubeRadius,
    unsigned radialSegments,
    unsigned tubularSegments,
    double   arc,
    double   thetaStart,
    double   thetaLength)
    : Geometry(BuildTorus(
          radius,
          tubeRadius,
          radialSegments,
          tubularSegments,
          arc,
          thetaStart,
          thetaLength)) {
}

/**
 * @brief Build a torus patch by sweeping a circular section around the Z axis.
 * @param radius Radius of the sweep.
 * @param tubeRadius Radius of the cross section.
 * @param radialSegments Cells around the tube.
 * @param tubularSegments Cells around the arc.
 * @param arc Sweep angle from local +X.
 * @param thetaStart First angle of the cross section.
 * @param thetaLength Sweep angle of the cross section.
 * @return Indexed geometry with analytic surface normals.
 */
std::shared_ptr<const Geometry> Geometry::Torus(
    float    radius,
    float    tubeRadius,
    unsigned radialSegments,
    unsigned tubularSegments,
    double   arc,
    double   thetaStart,
    double   thetaLength) {
    return std::make_shared<const TorusGeometry>(
        radius, tubeRadius, radialSegments, tubularSegments, arc, thetaStart, thetaLength);
}

}  // namespace XOS::Nerion
