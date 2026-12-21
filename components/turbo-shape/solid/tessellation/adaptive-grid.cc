/**
 * @file adaptive-grid.cc
 * @brief Refines rectangular parameter cells without leaving hanging display edges.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "grid.h"

#include "solid/nurbs/basis-rows.h"
#include "solid/nurbs/homogeneous.h"

#include <limits>
#include <numeric>

namespace XOS::TS::Solid {

namespace Detail {
namespace {
/**
 * @brief Adds mandatory knot locations and samples within polynomial spans.
 * @param surface Exact shape.
 * @param grid Native parameter limits and minimum spacing requests.
 * @param d Parameter axis.
 * @return Sorted grid lines, empty when a full break would connect separate sheets.
 */
std::vector<double> Initial(const Surface& surface, const Grid& grid, int d) {
    const auto          r = grid.bounds_[d];
    const auto          n = grid.steps_[d];
    std::vector<double> result;
    result.reserve(n + 1);
    for (std::size_t i = 0; i <= n; ++i) {
        result.push_back(std::lerp(r.x, r.y, double(i) / n));
    }
    const Basis* basis = nullptr;
    if (const auto* net = std::get_if<Tensor>(surface.Form())) {
        basis = &net->basis_[d];
    } else if (const auto* turn = std::get_if<Revolution>(surface.Form());
               turn && d == int(turn->swap_)) {
        basis = &turn->profile_.Space();
    }
    if (basis) {
        const auto knots = basis->Knots();
        for (auto i = std::size_t(basis->Degree()); i < basis->Count(); ++i) {
            const double a = std::max(r.x, knots[i]), b = std::min(r.y, knots[i + 1]);
            if (!(a < b)) {
                continue;
            }
            /*
             * A knot of multiplicity p + 1 can have two distinct positions.
             * A single grid line cannot represent both one-sided limits.
             */
            if (knots[i + 1] <= r.y && knots[i + 1] < basis->Range().y &&
                knots[i + 1] == knots[i + 1 + basis->Degree()]) {
                return {};
            }
            for (unsigned k = 0; k < basis->Degree(); ++k) {
                result.push_back(std::lerp(a, b, double(k) / basis->Degree()));
            }
        }
    }
    std::ranges::sort(result);
    result.erase(std::unique(result.begin(), result.end()), result.end());
    return result;
}

/**
 * @brief Inserts common edge midpoints on every marked strip.
 * @param lines Parameter values to refine.
 * @param marked Flags per interval.
 * @return False if floating point precision precludes further subdivision.
 */
bool Split(std::vector<double>& lines, std::span<const unsigned char> marked) {
    const auto count = std::count(marked.begin(), marked.end(), 1);
    if (!count) {
        return true;
    }
    std::size_t target = lines.size() + count;
    lines.resize(target);
    lines[--target] = lines[marked.size()];
    for (std::size_t i = marked.size(); i-- > 0;) {
        if (marked[i]) {
            const double mid = std::midpoint(lines[i], lines[i + 1]);
            if (!(lines[i] < mid && mid < lines[i + 1])) {
                return false;
            }
            lines[--target] = mid;
        }
        lines[--target] = lines[i];
    }
    return true;
}

/**
 * @brief Detects one collapsed boundary from its complete knot-aware row and singular tangents.
 * @param jets U-fastest samples.
 * @param grid Current grid dimensions.
 * @param side Left, right, bottom or top.
 * @return True for a geometrically constant row to roundoff.
 */
bool IsPole(std::span<const SurfaceJet> jets, const Grid& grid, int side) {
    const auto [u, v]   = grid.steps_;
    const auto   start  = side == 1 ? u : side == 3 ? v * (u + 1) : 0;
    const auto   step   = side < 2 ? u + 1 : 1;
    const auto&  anchor = jets[start].point_;
    const double threshold =
        64. * std::numeric_limits<double>::epsilon() * std::max(1., glm::length(anchor));
    for (std::size_t i = 0; i <= (side < 2 ? v : u); ++i) {
        const auto& jet = jets[start + i * step];
        if (glm::distance(jet.point_, anchor) > threshold ||
            glm::length(side < 2 ? jet.dv_ : jet.du_) > threshold) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Finds a regular inward normal for a point on a collapsed boundary.
 * @param surface Parametric patch.
 * @param grid Sampling bounds and collapsed sides.
 * @param uv Native position to evaluate.
 * @param jet Current derivatives before moving inward.
 * @return Finite unit normal, absent at an unresolved singularity.
 */
std::optional<glm::dvec3>
FindNormal(const Surface& surface, const Grid& grid, glm::dvec2 uv, const SurfaceJet& jet) {
    bool pole = false;
    for (int d = 0; d < 2; ++d) {
        const auto r = grid.bounds_[d];
        if ((grid.poles_[2 * d] && uv[d] == r.x) || (grid.poles_[2 * d + 1] && uv[d] == r.y)) {
            uv[d] = std::lerp(uv[d], std::midpoint(r.x, r.y), 2.e-6);
            pole  = true;
        }
    }
    if (!pole) {
        return jet.Normal();
    }
    const auto sample = surface.Jet(uv.x, uv.y, 1);
    return sample ? sample->Normal() : std::nullopt;
}
}

/**
 * @brief Tests edge midpoints, both triangle centers and the diagonal against the surface.
 * @param surface Exact geometry.
 * @param grid Native station plan, updated with the final counts.
 * @param options Deviation and size limits.
 * @param mesh Candidate vertex streams.
 * @param stations Optional aligned sampling lines for adjacent patches.
 * @return Success only for a complete conforming grid.
 */
MeshStatus SamplePatch(
    const Surface&                      surface,
    Grid&                               grid,
    const TessellationOptions&          options,
    RenderMesh&                         mesh,
    std::array<std::vector<double>, 2>* stations) {
    if (!grid.Fits(options)) {
        return MeshStatus::BUDGET;
    }
    if (const auto* net = surface.ControlNet()) {
        if (!MatchingEndSpans(net->basis_[0]) || !MatchingEndSpans(net->basis_[1])) {
            return MeshStatus::PRECISION;
        }
    }
    std::array<std::vector<double>, 2> local;
    auto&                              lines = stations ? *stations : local;
    auto&                              u     = lines[0];
    auto&                              v     = lines[1];
    if (u.empty() && v.empty()) {
        u = Initial(surface, grid, 0);
        v = Initial(surface, grid, 1);
    }
    if (u.empty() || v.empty()) {
        return MeshStatus::TOPOLOGY;
    }
    std::vector<SurfaceJet>    jets;
    std::vector<unsigned char> splitU, splitV;
    const auto                 bounds = grid.bounds_;
    const auto                 budget = options.tolerance_;
    for (unsigned pass = 0; pass < 32; ++pass) {
        const auto nx = u.size() - 1, ny = v.size() - 1;
        grid.steps_ = {nx, ny};
        if (!grid.Fits(options)) {
            return MeshStatus::BUDGET;
        }
        if (!surface.SampleGrid(u, v, jets, 1)) {
            return MeshStatus::SINGULAR;
        }
        if (!pass) {
            for (int side = 0; side < 4; ++side) {
                grid.poles_[side] = IsPole(jets, grid, side);
            }
            if (!grid.Fits(options)) {
                return MeshStatus::SINGULAR;
            }
        }

        /*
         * Account for both float conversion and any seam snap before refining.
         * All remaining error checks use absolute world-space distances.
         */
        const auto at = [&](std::size_t i, std::size_t j) -> const glm::dvec3& {
            return jets[j * u.size() + i].point_;
        };
        double packing = 0.;
        for (std::size_t j = 0; j <= ny; ++j) {
            for (std::size_t i = 0; i <= nx; ++i) {
                const bool  pu = (!i && grid.poles_[0]) || (i == nx && grid.poles_[1]);
                const bool  pv = (!j && grid.poles_[2]) || (j == ny && grid.poles_[3]);
                const auto& source =
                    at(pv || (grid.closed_[0] && i == nx) ? 0 : i,
                       pu || (grid.closed_[1] && j == ny) ? 0 : j);
                const auto local = source - options.origin_;
                if (!Finite(local) ||
                    glm::any(glm::greaterThan(
                        glm::abs(local), glm::dvec3(std::numeric_limits<float>::max())))) {
                    return MeshStatus::PRECISION;
                }
                const auto stored = glm::dvec3(glm::vec3(local)) + options.origin_;
                packing           = std::max(packing, glm::distance(at(i, j), stored));
            }
        }
        if (!(packing < budget)) {
            return MeshStatus::PRECISION;
        }

        splitU.assign(nx, 0);
        splitV.assign(ny, 0);
        double     worst = 0.;
        const auto check = [&](double x, double y, const glm::dvec3& guess) {
            const auto   p = surface.Point(x, y);
            const double delta =
                p ? glm::distance(*p, guess) : std::numeric_limits<double>::infinity();
            worst = std::max(worst, delta);
            return delta + packing > budget;
        };
        for (std::size_t j = 0; j <= ny; ++j) {
            for (std::size_t i = 0; i <= nx; ++i) {
                if (i < nx &&
                    check(std::midpoint(u[i], u[i + 1]), v[j], .5 * (at(i, j) + at(i + 1, j)))) {
                    splitU[i] = 1;
                }
                if (j < ny &&
                    check(u[i], std::midpoint(v[j], v[j + 1]), .5 * (at(i, j) + at(i, j + 1)))) {
                    splitV[j] = 1;
                }
            }
        }
        for (std::size_t j = 0; j < ny; ++j) {
            for (std::size_t i = 0; i < nx; ++i) {
                if (splitU[i] || splitV[j]) {
                    continue;
                }
                const auto sum = at(i, j) + at(i + 1, j + 1);
                const auto x   = [&](double t) { return std::lerp(u[i], u[i + 1], t); };
                const auto y   = [&](double t) { return std::lerp(v[j], v[j + 1], t); };
                if (check(x(.5), y(.5), .5 * sum) ||
                    check(x(2. / 3.), y(1. / 3.), (sum + at(i + 1, j)) / 3.) ||
                    check(x(1. / 3.), y(2. / 3.), (sum + at(i, j + 1)) / 3.)) {
                    splitU[i] = splitV[j] = 1;
                }
            }
        }

        if (!std::isfinite(worst)) {
            return MeshStatus::SINGULAR;
        }
        if (worst + packing > budget) {
            if (!Split(u, splitU) || !Split(v, splitV)) {
                return MeshStatus::PRECISION;
            }
            continue;
        }

        grid.Allocate(mesh, options);
        mesh.deviation_ = worst + packing;
        for (std::size_t j = 0; j <= ny; ++j) {
            for (std::size_t i = 0; i <= nx; ++i) {
                const auto id     = j * u.size() + i;
                const auto normal = FindNormal(surface, grid, {u[i], v[j]}, jets[id]);
                if (!normal) {
                    return MeshStatus::SINGULAR;
                }
                mesh.positions_[id] = glm::vec3(at(i, j) - options.origin_);
                mesh.normals_[id]   = glm::vec3(*normal);
                mesh.uvs_[id]       = {
                    float((u[i] - bounds[0].x) / (bounds[0].y - bounds[0].x)),
                    float((v[j] - bounds[1].x) / (bounds[1].y - bounds[1].x))};
            }
        }
        return MeshStatus::SUCCESS;
    }
    return MeshStatus::BUDGET;
}
}

}
