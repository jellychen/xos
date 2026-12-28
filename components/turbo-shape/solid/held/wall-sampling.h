/**
 * @file wall-sampling.h
 * @brief Shares meridian sampling and oriented triangle checks between sheet builders.
 */

#ifndef TS_SOLID_HELD_WALL_SAMPLING_H
#define TS_SOLID_HELD_WALL_SAMPLING_H

#include "solid/curve/curve.h"
#include "solid/tessellation/render-mesh.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Upper limit on stations in one tessellated meridian.
 */
constexpr std::size_t kStationLimit = 1u << 20;

/**
 * @brief Computes increasing parameters and an upper bound on each rational chord error.
 * @param basis Native meridian parameter space.
 * @param row Homogeneous controls in increasing parameter order.
 * @param limit Available chord budget.
 * @param stations Reused station parameters including the endpoints.
 * @param error Maximum deviation accumulated across all walls.
 * @return True if all control hulls lie within the requested chord bound.
 */
[[nodiscard]] bool WallStations(
    const Basis&                basis,
    std::span<const glm::dvec4> row,
    double                      limit,
    std::vector<double>&        stations,
    double&                     error);

/**
 * @brief Verifies the winding of a packed triangle against all incident normals.
 * @param mesh Candidate attribute streams.
 * @param tri Oriented triangle to check.
 * @return True for a noncollapsed triangle with consistent orientation.
 */
[[nodiscard]] bool WallTriangle(const RenderMesh& mesh, glm::uvec3 tri);

}

#endif
