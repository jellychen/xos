/**
 * @file torus-knot.cc
 * @brief Closed tube geometry for a torus knot with independent texture seams.
 */

#include "primitive/torus-knot.h"

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>

#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <utility>

namespace XOS::Nerion {
namespace {

/**
 * @brief Sample the center of the swept tube in double precision.
 * @param angle Azimuth around the torus axis in radians.
 * @param radius Centerline scale in world units.
 * @param windingRatio Cross-section angle per radian of azimuth.
 * @return Position along the knot's centerline.
 */
glm::dvec3 KnotCenter(double angle, double radius, double windingRatio) {
    // The centerline travels around a torus whose minor radius is half its major radius.
    const auto section = angle * windingRatio;
    const auto radial  = radius * (1.0 + 0.5 * std::cos(section));
    return {radial * std::cos(angle), radial * std::sin(angle), 0.5 * radius * std::sin(section)};
}

}  // namespace

/**
 * @brief Sample a closed frame along the knot and stitch its circular sections into a mesh.
 * @param radius Positive radius of the torus curve.
 * @param tubeRadius Positive radius of the swept cross section.
 * @param tubularSegments Number of closed segments along the curve.
 * @param radialSegments Number of segments around a section.
 * @param p Positive winding count around the torus axis.
 * @param q Positive winding count around the torus cross section.
 * @return Indexed triangle mesh with continuous tube normals.
 * @throws std::invalid_argument If dimensions, winding or segment counts are invalid.
 * @throws std::length_error If the tessellation exceeds the indexed draw range.
 */
static Geometry BuildTorusKnot(
    float    radius,
    float    tubeRadius,
    unsigned tubularSegments,
    unsigned radialSegments,
    unsigned p,
    unsigned q) {
    if (!(radius > 0) || !(tubeRadius > 0) ||
        1.5 * radius + tubeRadius > std::numeric_limits<float>::max() || tubularSegments < 3 ||
        radialSegments < 3 || p == 0 || q == 0) {
        throw std::invalid_argument(
            "Torus knot dimensions, winding and segment counts are invalid");
    }

    // Check products before reserving and keep index counts representable by signed draw APIs.
    const auto stride = static_cast<std::uint64_t>(radialSegments) + 1;
    const auto rings  = static_cast<std::uint64_t>(tubularSegments) + 1;
    if (stride > std::numeric_limits<std::uint32_t>::max() / rings ||
        tubularSegments > std::numeric_limits<int>::max() / 6 / radialSegments) {
        throw std::length_error("Torus knot tessellation exceeds the indexed draw range");
    }
    std::vector<Vertex>        vertices;
    std::vector<std::uint32_t> indices;
    vertices.reserve(stride * rings);
    indices.reserve(static_cast<std::size_t>(tubularSegments) * radialSegments * 6);

    // Match the reference's direction and tube phase using a short chord at each ring.
    constexpr double kChordAngle  = 0.01;
    constexpr double kTurn        = 2.0 * std::numbers::pi;
    const auto       windingRatio = static_cast<double>(q) / p;
    for (unsigned ring = 0; ring <= tubularSegments; ++ring) {
        const auto u = static_cast<double>(ring) / tubularSegments;
        // At the duplicate seam, reuse ring zero's frame and assign the other UV endpoint.
        const auto angle    = ring == tubularSegments ? 0.0 : u * p * kTurn;
        const auto center   = KnotCenter(angle, radius, windingRatio);
        const auto next     = KnotCenter(angle + kChordAngle, radius, windingRatio);
        const auto tangent  = next - center;
        const auto binormal = glm::normalize(glm::cross(tangent, center + next));
        const auto normal   = glm::normalize(glm::cross(binormal, tangent));
        for (unsigned point = 0; point <= radialSegments; ++point) {
            const auto v = static_cast<double>(point) / radialSegments;
            // Duplicate the radial seam as well to keep its UVs independently addressable.
            const auto phase   = point == radialSegments ? 0.0 : v * kTurn;
            const auto outward = std::sin(phase) * binormal - std::cos(phase) * normal;
            const auto surface = center + static_cast<double>(tubeRadius) * outward;
            vertices.push_back({
                {static_cast<float>(surface.x),
                 static_cast<float>(surface.y),
                 static_cast<float>(surface.z)},
                {static_cast<float>(u), static_cast<float>(1.0 - v)},
                {static_cast<float>(outward.x),
                 static_cast<float>(outward.y),
                 static_cast<float>(outward.z)},
                {},
                0,
            });
        }
    }

    // Join successive rings with two outward-facing triangles per grid cell.
    for (unsigned ring = 0; ring < tubularSegments; ++ring) {
        for (unsigned point = 0; point < radialSegments; ++point) {
            const auto start = static_cast<std::uint32_t>(ring * stride + point);
            const auto end   = static_cast<std::uint32_t>((ring + 1) * stride + point);
            indices.insert(indices.end(), {start, end, start + 1, end, end + 1, start + 1});
        }
    }
    return Geometry(std::move(vertices), std::move(indices));
}

/**
 * @brief Sample a closed frame along the knot and stitch its circular sections into a mesh.
 * @param radius Positive radius of the torus curve.
 * @param tubeRadius Positive radius of the swept cross section.
 * @param tubularSegments Number of closed segments along the curve.
 * @param radialSegments Number of segments around a section.
 * @param p Positive winding count around the torus axis.
 * @param q Positive winding count around the torus cross section.
 * @throws std::invalid_argument If dimensions, winding or segment counts are invalid.
 * @throws std::length_error If the tessellation exceeds the indexed draw range.
 */
TorusKnotGeometry::TorusKnotGeometry(
    float    radius,
    float    tubeRadius,
    unsigned tubularSegments,
    unsigned radialSegments,
    unsigned p,
    unsigned q)
    : Geometry(BuildTorusKnot(radius, tubeRadius, tubularSegments, radialSegments, p, q)) {
}

/**
 * @brief Sample a closed frame along the knot and stitch its circular sections into a mesh.
 * @param radius Positive radius of the torus curve.
 * @param tubeRadius Positive radius of the swept cross section.
 * @param tubularSegments Number of closed segments along the curve.
 * @param radialSegments Number of segments around a section.
 * @param p Positive winding count around the torus axis.
 * @param q Positive winding count around the torus cross section.
 * @return Indexed triangle mesh with continuous tube normals.
 * @throws std::invalid_argument If dimensions, winding or segment counts are invalid.
 * @throws std::length_error If the tessellation exceeds the indexed draw range.
 */
std::shared_ptr<const Geometry> Geometry::TorusKnot(
    float    radius,
    float    tubeRadius,
    unsigned tubularSegments,
    unsigned radialSegments,
    unsigned p,
    unsigned q) {
    return std::make_shared<const TorusKnotGeometry>(
        radius, tubeRadius, tubularSegments, radialSegments, p, q);
}

}  // namespace XOS::Nerion
