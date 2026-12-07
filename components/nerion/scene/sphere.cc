/**
 * @file sphere.cc
 * @brief Builds a sphere with indexed triangles and an equirectangular UV layout.
 */

#include "geometry.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <utility>

namespace XOS::Nerion {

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
    if (!(radius > 0) || !std::isfinite(radius) || widthSegments < 3 || heightSegments < 2) {
        throw std::invalid_argument("A sphere needs positive radius and at least 3 by 2 segments");
    }
    // The seam keeps separate UVs at U=0 and U=1, even where positions coincide.
    const auto columns = static_cast<std::uint64_t>(widthSegments) + 1;
    const auto rows    = static_cast<std::uint64_t>(heightSegments) + 1;
    if (columns > std::numeric_limits<std::uint32_t>::max() / rows ||
        widthSegments > std::numeric_limits<int>::max() / 6 / (heightSegments - 1)) {
        throw std::length_error("Sphere tessellation exceeds the indexed draw range");
    }

    std::vector<Vertex> vertices;
    vertices.reserve(columns * rows);
    for (unsigned y = 0; y <= heightSegments; ++y) {
        // Sample the elevation across the full north-to-south range.
        const double v        = static_cast<double>(y) / heightSegments;
        const double vertical = std::cos(v * std::numbers::pi);
        const double radial   = std::sqrt(std::max(0.0, 1.0 - vertical * vertical));
        // Half a cell offsets the pole UVs to the centers of the adjoining pole triangles.
        const double poleOffset = (y == 0 ? 0.5 : y == heightSegments ? -0.5 : 0) / widthSegments;
        // Duplicate the seam vertex because the same position needs both endpoint UVs.
        for (unsigned x = 0; x <= widthSegments; ++x) {
            const double u     = static_cast<double>(x) / widthSegments;
            const double angle = 2 * std::numbers::pi * u;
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
    indices.reserve(static_cast<std::size_t>(widthSegments) * (heightSegments - 1) * 6);
    for (unsigned y = 0; y < heightSegments; ++y) {
        for (unsigned x = 0; x < widthSegments; ++x) {
            const auto top    = static_cast<std::uint32_t>(y * columns + x);
            const auto bottom = static_cast<std::uint32_t>((y + 1) * columns + x);
            // At the north pole the first triangle collapses to a line, so emit only its partner.
            if (y != 0) {
                indices.insert(indices.end(), {top + 1, top, bottom + 1});
            }
            // At the south pole the second triangle collapses in the same way.
            if (y != heightSegments - 1) {
                indices.insert(indices.end(), {top, bottom, bottom + 1});
            }
        }
    }
    return std::make_shared<const Geometry>(std::move(vertices), std::move(indices));
}

}  // namespace XOS::Nerion
