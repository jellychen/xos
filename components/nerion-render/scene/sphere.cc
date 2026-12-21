/**
 * @file sphere.cc
 * @brief Builds a sphere with indexed triangles and an equirectangular UV layout.
 */

#include "primitive/sphere.h"
#include "primitive/surface.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <utility>

namespace XOS::Nerion {

/**
 * @brief Sample a spherical patch with seam and pole UV handling.
 * @param radius Sphere radius in local units.
 * @param widthSegments Number of azimuth cells.
 * @param heightSegments Number of polar cells.
 * @param phiStart First azimuth angle.
 * @param phiLength Azimuth sweep.
 * @param thetaStart First polar angle measured from positive Y.
 * @param thetaLength Polar sweep toward negative Y.
 * @return Indexed spherical patch.
 */
static Geometry BuildSphere(
    float    radius,
    unsigned widthSegments,
    unsigned heightSegments,
    double   phiStart,
    double   phiLength,
    double   thetaStart,
    double   thetaLength) {
    Detail::ValidateSweep(phiStart, phiLength);
    if (!(thetaStart >= 0 && thetaStart < std::numbers::pi) || !Detail::Positive(thetaLength)) {
        throw std::invalid_argument("Sphere latitude is outside the polar range");
    }
    const double thetaEnd = std::min(thetaStart + thetaLength, std::numbers::pi);
    const bool   north    = thetaStart == 0;
    const bool   south    = thetaEnd == std::numbers::pi;
    if (!(radius > 0) || !std::isfinite(radius) || widthSegments < 3 || heightSegments < 2) {
        throw std::invalid_argument("A sphere needs positive radius and at least 3 by 2 segments");
    }
    // The seam keeps separate UVs at U=0 and U=1, even where positions coincide.
    const auto columns = static_cast<std::uint64_t>(widthSegments) + 1;
    const auto rows    = static_cast<std::uint64_t>(heightSegments) + 1;
    if (columns > std::numeric_limits<std::uint32_t>::max() / rows ||
        std::uint64_t{widthSegments} >
            Detail::kGeometryDrawLimit / 3 /
                (2 * std::uint64_t{heightSegments} - unsigned(north) - unsigned(south))) {
        throw std::length_error("Sphere tessellation exceeds the indexed draw range");
    }

    std::vector<Vertex> vertices;
    vertices.reserve(columns * rows);
    for (unsigned y = 0; y <= heightSegments; ++y) {
        // Sample the elevation across the full north-to-south range.
        const double v        = static_cast<double>(y) / heightSegments;
        const double vertical = std::cos(std::lerp(thetaStart, thetaEnd, v));
        const double radial   = std::sqrt(std::max(0.0, 1.0 - vertical * vertical));
        // Half a cell offsets the pole UVs to the centers of the adjoining pole triangles.
        const double poleOffset = (y == 0 && north                ? 0.5
                                   : y == heightSegments && south ? -0.5
                                                                  : 0) /
                                  widthSegments;
        // Duplicate the seam vertex because the same position needs both endpoint UVs.
        for (unsigned x = 0; x <= widthSegments; ++x) {
            const double u     = static_cast<double>(x) / widthSegments;
            const double angle = Detail::SweepAngle(phiStart, phiLength, x, widthSegments);
            const Vec3   normal{
                static_cast<float>(-radial * std::cos(angle)),
                static_cast<float>(vertical),
                static_cast<float>(radial * std::sin(angle))};
            vertices.push_back({
                {radius * normal.x_, radius * normal.y_, radius * normal.z_},
                {static_cast<float>(u + poleOffset), static_cast<float>(v)},
                normal,
                {},
                0
            });
        }
    }
    // Each grid cell contributes two triangles, except at poles where one edge has zero length.
    std::vector<std::uint32_t> indices;
    indices.reserve(
        static_cast<std::size_t>(widthSegments) *
        (2 * std::size_t{heightSegments} - unsigned(north) - unsigned(south)) * 3);
    for (unsigned y = 0; y < heightSegments; ++y) {
        for (unsigned x = 0; x < widthSegments; ++x) {
            const auto top    = static_cast<std::uint32_t>(y * columns + x);
            const auto bottom = static_cast<std::uint32_t>((y + 1) * columns + x);
            // At the north pole the first triangle collapses to a line, so emit only its partner.
            if (y != 0 || !north) {
                indices.insert(indices.end(), {top + 1, top, bottom + 1});
            }
            // At the south pole the second triangle collapses in the same way.
            if (y != heightSegments - 1 || !south) {
                indices.insert(indices.end(), {top, bottom, bottom + 1});
            }
        }
    }
    return Geometry(std::move(vertices), std::move(indices));
}

/**
 * @brief Create an indexed sphere centered at the origin, with analytic normals and top-down
 * UVs.
 * @param radius Positive distance from the center to the surface.
 * @param widthSegments Number of segments around the equator, at least three.
 * @param heightSegments Number of segments from pole to pole, at least two.
 * @return Sphere geometry ready to share across materials and meshes.
 */
static Geometry BuildSphere(float radius, unsigned widthSegments, unsigned heightSegments) {
    return BuildSphere(
        radius, widthSegments, heightSegments, 0, Detail::kTurn, 0, std::numbers::pi);
}

/**
 * @brief Sample a spherical patch with seam and pole UV handling.
 * @param radius Sphere radius in local units.
 * @param widthSegments Number of azimuth cells.
 * @param heightSegments Number of polar cells.
 * @param phiStart First azimuth angle.
 * @param phiLength Azimuth sweep.
 * @param thetaStart First polar angle measured from positive Y.
 * @param thetaLength Polar sweep toward negative Y.
 */
SphereGeometry::SphereGeometry(
    float    radius,
    unsigned widthSegments,
    unsigned heightSegments,
    double   phiStart,
    double   phiLength,
    double   thetaStart,
    double   thetaLength)
    : Geometry(BuildSphere(
          radius,
          widthSegments,
          heightSegments,
          phiStart,
          phiLength,
          thetaStart,
          thetaLength)) {
}

/**
 * @brief Sample a spherical patch with seam and pole UV handling.
 * @param radius Sphere radius in local units.
 * @param widthSegments Number of azimuth cells.
 * @param heightSegments Number of polar cells.
 * @param phiStart First azimuth angle.
 * @param phiLength Azimuth sweep.
 * @param thetaStart First polar angle measured from positive Y.
 * @param thetaLength Polar sweep toward negative Y.
 * @return Indexed spherical patch.
 */
std::shared_ptr<const Geometry> Geometry::Sphere(
    float    radius,
    unsigned widthSegments,
    unsigned heightSegments,
    double   phiStart,
    double   phiLength,
    double   thetaStart,
    double   thetaLength) {
    return std::make_shared<const SphereGeometry>(
        radius, widthSegments, heightSegments, phiStart, phiLength, thetaStart, thetaLength);
}

/**
 * @brief Create an indexed sphere centered at the origin, with analytic normals and top-down
 * UVs.
 * @param radius Positive distance from the center to the surface.
 * @param widthSegments Number of segments around the equator, at least three.
 * @param heightSegments Number of segments from pole to pole, at least two.
 */
SphereGeometry::SphereGeometry(float radius, unsigned widthSegments, unsigned heightSegments)
    : Geometry(BuildSphere(radius, widthSegments, heightSegments)) {
}

/**
 * @brief Create an indexed sphere centered at the origin, with analytic normals and top-down
 * UVs.
 * @param radius Positive distance from the center to the surface.
 * @param widthSegments Number of segments around the equator, at least three.
 * @param heightSegments Number of segments from pole to pole, at least two.
 * @return Sphere geometry ready to share across materials and meshes.
 */
std::shared_ptr<const Geometry>
Geometry::Sphere(float radius, unsigned widthSegments, unsigned heightSegments) {
    return std::make_shared<const SphereGeometry>(radius, widthSegments, heightSegments);
}

}  // namespace XOS::Nerion
