/**
 * @file edge-continuity.cc
 * @brief Normal sections across a pair of trimmed supports.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "edge-continuity.h"
#include "solid/topo/trim-geometry.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace Detail {

namespace {
/**
 * @brief Solves for the unit transverse direction in the tangent plane.
 * @param jet Second derivatives of the support.
 * @param normal Oriented unit normal.
 * @param tangent Unit tangent of the shared curve.
 * @return Signed normal curvature or no value for a singular section.
 */
std::optional<double> Section(const SurfaceJet& jet, glm::dvec3 normal, glm::dvec3 tangent) {
    const auto across = glm::cross(normal, tangent);
    const auto length = glm::length(across);
    if (!(length > 0.)) {
        return {};
    }
    const auto direction = across * (1. / length), cut = glm::cross(direction, normal);
    const auto a = glm::dot(jet.du_, direction), b = glm::dot(jet.dv_, direction);
    const auto c = glm::dot(jet.du_, cut), e = glm::dot(jet.dv_, cut);
    const auto det = a * e - b * c;
    if (!(std::abs(det) > 1.e-12 * glm::length(jet.du_) * glm::length(jet.dv_))) {
        return {};
    }
    const auto u = e / det, v = -c / det;
    const auto k =
        2. * glm::dot(.5 * v * v * jet.dvv_ + u * v * jet.duv_ + .5 * u * u * jet.duu_, normal);
    return std::isfinite(k) ? std::optional(k) : std::nullopt;
}
}

/**
 * @brief Measures continuity at 33 parameter stations of one directed edge.
 * @param shell Validated boundary with both face uses.
 * @param edge Edge index in the shell.
 * @return Highest order through G2 and maximum angle in degrees, absent if unmeasurable.
 */
std::optional<std::pair<int, double>> EdgeContinuity(const Boundary& shell, std::size_t edge) {
    const auto& g     = *shell.geometry_;
    const auto  pair  = shell.edges_[edge];
    const auto& curve = g.curves_[edge];
    const auto  chord =
        shell.vertices_[shell.uses_[pair.y].vertex_] - shell.vertices_[shell.uses_[pair.x].vertex_];
    int    order = 2;
    double angle = 0.;
    for (unsigned i = 0; i <= 32; ++i) {
        const auto t       = double(i) / 32.;
        auto       tangent = chord;
        if (curve) {
            const auto r   = curve->Space().Range();
            const auto jet = curve->Jet(std::lerp(r.x, r.y, t), 1);
            if (!jet) {
                return {};
            }
            tangent = (*jet)[1];
        }
        const auto speed = glm::length(tangent);
        if (!(speed > 0. && std::isfinite(speed))) {
            return {};
        }
        tangent *= 1. / speed;
        std::array<glm::dvec3, 2> points, normals;
        std::array<double, 2>     curvature;
        for (unsigned j = 0; j < 2; ++j) {
            const auto use = pair[j], face = shell.loops_[shell.uses_[use].loop_].face_;
            const auto uv = shell.TrimPoint(use, j ? 1. - t : t);
            if (!uv) {
                return {};
            }
            const auto jet = g.surfaces_[face].Jet(uv->x, uv->y, 2);
            if (!jet) {
                return {};
            }
            const auto n = jet->Normal();
            if (!n) {
                return {};
            }
            points[j]    = jet->point_;
            normals[j]   = g.reversed_[face] ? -*n : *n;
            const auto k = Section(*jet, normals[j], tangent);
            if (!k) {
                return {};
            }
            curvature[j] = *k;
        }
        const auto dot     = glm::dot(normals[0], normals[1]);
        const auto degrees = std::acos(std::clamp(dot, -1., 1.)) * 180. / std::numbers::pi;
        const auto jump    = std::abs(curvature[0] - (dot < 0. ? -curvature[1] : curvature[1]));
        angle              = std::max(angle, degrees);
        const auto gap     = glm::distance(points[0], points[1]);
        order = std::min(order, gap > 1.e-3 ? -1 : degrees > 1. ? 0 : jump > 1.e-2 ? 1 : 2);
    }
    return std::pair{order, angle};
}
}
}
