/**
 * @file band-grid.cc
 * @brief Samples circular fillets in angular coordinates with shared spatial seams.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "patch-tile.h"
#include "wall-grid.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {
/**
 * @brief Inserts uniform stations before adjacent tile lines are transferred.
 * @param line Retained normalized coordinates.
 * @param count Desired number of intervals.
 * @return Whether the sampling budget admits the line.
 */
bool Stations(std::vector<double>& line, double count) {
    if (!line.empty()) {
        return true;
    }
    if (!(count >= 1. && count <= 65535.)) {
        return false;
    }
    line.reserve(std::size_t(count) + 1);
    for (unsigned i = 0; i <= unsigned(count); ++i) {
        line.push_back(i / count);
    }
    return true;
}
}

/**
 * @brief Interpolates the angular coordinates of the two rails at every row.
 * @details For each cell, bound the interpolation error by the angular
 * variances and the maximum second derivatives of the circular sweep.
 * @param shell Validated candidate.
 * @param face Band face.
 * @param grid Grid descriptor.
 * @param options Linear tolerance after seam allowance.
 * @param tile Persistent normalized stations and packed mesh.
 * @return Precision failure on an unresolved cell.
 */
MeshStatus SampleBand(
    const Boundary&            shell,
    unsigned                   face,
    Grid&                      grid,
    const TessellationOptions& options,
    PatchTile&                 tile) {
    const auto& g     = *shell.geometry_;
    const auto& band  = *g.Band(face);
    const auto& frame = band.frame_;
    const auto  axis  = glm::cross(frame.du_, frame.dv_);
    const auto  minor = std::abs(band.rise_);
    const auto  outer = band.radius_ + minor;
    const auto  sign  = std::copysign(1., band.rise_);
    auto& [u, v]      = tile.lines_;
    if (!Stations(u, std::max(4., std::ceil(2.8 * std::sqrt(outer / options.tolerance_)))) ||
        !Stations(v, std::max(4., std::ceil(1.6 * std::sqrt(minor / options.tolerance_))))) {
        return MeshStatus::BUDGET;
    }
    grid.steps_ = {u.size() - 1, v.size() - 1};
    if (!grid.Fits(options)) {
        return MeshStatus::BUDGET;
    }

    const auto angles = [&](unsigned side, double station, glm::dvec2& result) {
        const auto use   = band.uses_[side];
        const auto index = shell.uses_[use].edge_;
        const auto t     = EdgeParameter(shell, use, station);
        if (!t) {
            return false;
        }
        const auto& edge = *g.curves_[index];
        const auto  uv   = band.Point(std::get<Tensor>(*g.surfaces_[face].Form()), side, edge, *t);
        const auto  p    = uv ? shell.FacePoint(face, *uv) : std::nullopt;
        if (!p) {
            return false;
        }
        const auto d = *p - frame.origin_;
        const auto x = glm::dot(d, frame.du_), y = glm::dot(d, frame.dv_);
        result = {
            std::atan2(y, x),
            std::atan2(sign * glm::dot(d, axis), std::hypot(x, y) - band.radius_)};
        return true;
    };
    std::vector<glm::dvec2> fractions(u.size());
    for (unsigned s = 0; s < 2; ++s) {
        glm::dvec2 a, b, p;
        if (!angles(s, 0., a) || !angles(s, 1., b) || !(a.x < b.x)) {
            return MeshStatus::TOPOLOGY;
        }
        for (std::size_t i = 0; i < u.size(); ++i) {
            if (!angles(s, u[i], p)) {
                return MeshStatus::PRECISION;
            }
            fractions[i][s] = (p.x - a.x) / (b.x - a.x);
        }
    }

    auto& mesh = tile.mesh_;
    grid.Allocate(mesh, options);
    std::vector<glm::dvec2> previous(u.size());
    double                  error = 0., packing = 0.;
    for (std::size_t j = 0; j < v.size(); ++j) {
        glm::dvec2 left, right, diagonal{};
        if (!angles(2, v[j], left) || !angles(3, v[j], right)) {
            return MeshStatus::PRECISION;
        }
        for (std::size_t i = 0; i < u.size(); ++i) {
            const auto id     = j * u.size() + i;
            const auto f      = std::lerp(fractions[i].x, fractions[i].y, v[j]);
            const auto p      = left + f * (right - left);
            const auto radial = std::cos(p.x) * frame.du_ + std::sin(p.x) * frame.dv_;
            const auto normal = sign * std::cos(p.y) * radial + std::sin(p.y) * axis;
            const auto point =
                (frame.origin_ - options.origin_) + band.radius_ * radial + band.rise_ * normal;
            mesh.positions_[id] = glm::vec3(point);
            mesh.normals_[id]   = glm::vec3(normal);
            mesh.uvs_[id]       = {u[i], v[j]};
            packing = std::max(packing, glm::distance(point, glm::dvec3(mesh.positions_[id])));
            if (i && j) {
                const auto lo =
                    glm::min(glm::min(diagonal, previous[i]), glm::min(previous[i - 1], p));
                const auto hi =
                    glm::max(glm::max(diagonal, previous[i]), glm::max(previous[i - 1], p));
                const auto span = hi - lo;
                const auto bound =
                    outer * span.x * span.x + minor * span.y * (2. * span.x + span.y);
                error = std::max(error, .125 * bound);
            }
            diagonal    = previous[i];
            previous[i] = p;
        }
    }
    mesh.deviation_ = error + packing;
    return mesh.deviation_ <= options.tolerance_ ? MeshStatus::SUCCESS : MeshStatus::PRECISION;
}

}
