/**
 * @file wall-sampling.cc
 * @brief Subdivides positive-weight generator curves and checks the packed triangle orientation.
 * @details Adapted from NVIDIA SMLib. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "wall-sampling.h"
#include "solid/curve/curve-partition.h"

#include <algorithm>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {
using Point = glm::dvec3;
}

/**
 * @brief Computes increasing parameters and an upper bound on each rational chord error.
 * @param basis Native meridian parameter space.
 * @param row Homogeneous controls in increasing parameter order.
 * @param limit Available chord budget.
 * @param stations Reused station parameters including the endpoints.
 * @param error Maximum deviation accumulated across all walls.
 * @return True if all control hulls lie within the requested chord bound.
 */
bool WallStations(
    const Basis&                basis,
    std::span<const glm::dvec4> row,
    double                      limit,
    std::vector<double>&        stations,
    double&                     error) {
    const auto range = basis.Range();
    stations.clear();
    stations.push_back(range.x);
    if (basis.Count() == 2) {
        stations.push_back(range.y);
        return true;
    }
    const auto curve = Curve::Create(basis, row);
    if (!curve) {
        return false;
    }
    const auto point  = [](glm::dvec4 p) { return Point(p) / p.w; };
    double     length = 0.;
    for (std::size_t i = 1; i < row.size(); ++i) {
        length += glm::distance(point(row[i - 1]), point(row[i]));
    }
    bool       valid = true;
    const auto visit = [&](glm::dvec2 interval, double, std::span<const glm::dvec4> poles) {
        const auto a = point(poles.front()), axis = point(poles.back()) - a;
        const auto square = glm::dot(axis, axis);
        if (!valid || interval.x != stations.back() || !(square > 0.) ||
            stations.size() >= kStationLimit) {
            valid = false;
            return;
        }
        for (const auto p : poles.subspan(1, poles.size() - 2)) {
            const auto delta = point(p) - a;
            const auto t     = std::clamp(glm::dot(delta, axis) / square, 0., 1.);
            error            = std::max(error, glm::length(delta - t * axis));
        }
        stations.push_back(interval.y);
    };
    Detail::CurvePartition split(15., visit);
    return split.Build(*curve, range, length / limit) && valid && stations.back() == range.y &&
           error <= limit;
}

/**
 * @brief Verifies the winding of a packed triangle against all incident normals.
 * @param mesh Candidate attribute streams.
 * @param tri Oriented triangle to check.
 * @return True for a noncollapsed triangle with consistent orientation.
 */
bool WallTriangle(const RenderMesh& mesh, glm::uvec3 tri) {
    const auto a = Point(mesh.positions_[tri.x]);
    const auto normal =
        glm::cross(Point(mesh.positions_[tri.y]) - a, Point(mesh.positions_[tri.z]) - a);
    for (const auto id : {tri.x, tri.y, tri.z}) {
        if (!(glm::dot(normal, Point(mesh.normals_[id])) > 0.)) {
            return false;
        }
    }
    return true;
}

}
