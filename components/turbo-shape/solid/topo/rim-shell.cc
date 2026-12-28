/**
 * @file rim-shell.cc
 * @brief Sews traced chamfers to the stock wall and both cap planes.
 * @details Uses the directed periodic loops of NVIDIA USD BRep. See solid/NOTICE.
 */

#include "periodic-turn.h"

#include "body-data.h"
#include "solid/blend/rim-face.h"
#include "solid/blend/rail-zone.h"
#include "solid/blend/rim-properties.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {

using Index          = std::uint32_t;
constexpr auto kNone = std::numeric_limits<Index>::max();

/**
 * @brief Verifies one turn with strictly positive polar speed on every cubic span.
 * @details Each span stays in an open half-plane and has ordered control rays.
 * Every interpolated section of the ruled bevel uses a positive radial scale.
 * @param ring Traced rail.
 * @param level Expected axial coordinate.
 * @param radius Expected seam radius.
 * @param slack Roundoff budget at stock scale.
 * @return True only for one simple positive turn.
 */
bool Simple(const Curve& ring, double level, double radius, double slack) {
    const auto row = ring.Controls();
    if (row.front() != row.back() || row.front().x != radius || row.front().y != 0.) {
        return false;
    }
    unsigned crossings = 0;
    for (std::size_t i = 0; i < row.size(); ++i) {
        const auto& p = row[i];
        if (p.w != 1. || p.z != level) {
            return false;
        }
        if (i % 3 == 0 && std::abs(std::hypot(p.x, p.y) - radius) > slack) {
            return false;
        }
        if (i) {
            const auto& a     = row[i - 1];
            const auto& start = row[((i - 1) / 3) * 3];
            if (!(a.x * p.y > a.y * p.x && start.x * p.x + start.y * p.y > 0.)) {
                return false;
            }
            crossings += a.y < 0. && p.y >= 0.;
        }
    }
    return crossings == 1;
}

/**
 * @brief Builds one physical curve per ring and one seam between successive rings.
 * @param g Output geometry with all edge slots reserved.
 * @param faces Original face records before moving their trims.
 * @param stock Radius, height and both setbacks.
 * @param bounds Per-ring separation for the wall uses.
 * @param slack Numerical resolution.
 * @return False on a folded rail, open seam or excessive gap.
 */
bool Rings(
    TrimGeometry&            g,
    std::span<const RimFace> faces,
    glm::dvec4               stock,
    std::array<double, 4>&   bounds,
    double                   slack) {
    const auto [radius, height, lower, upper] = std::array{stock.x, stock.y, stock.z, stock.w};
    const Index first = lower > 0., last = first + 1;
    const auto& wall      = faces[upper > 0. ? 1 : 0];
    auto&       curves    = g.curves_;
    const auto  generator = wall.surface_.IsoCurveChecked(0, 0.);
    if (!generator) {
        return false;
    }
    curves[2 * first + 1]        = generator->Segment(lower, height - upper);
    g.tolerances_[2 * first + 1] = 1.e-5;
    for (bool high : {false, true}) {
        const double setback = high ? upper : lower;
        const double level   = high ? height : 0.;
        const Index  ring    = high ? last : first;
        const Index  contact = 2 * ring;
        if (setback == 0.) {
            curves[contact]        = wall.surface_.IsoCurveChecked(1, level);
            g.tolerances_[contact] = 1.e-5;
            continue;
        }

        const auto& bevel = faces[3 + (high && lower > 0.)].surface_;
        const Index end   = high ? contact + 2 : contact - 2;
        const Index seam  = (contact + end) / 2;
        curves[end]       = bevel.IsoCurveChecked(1, high ? 1. : 0.);
        curves[contact]   = bevel.IsoCurveChecked(1, high ? 0. : 1.);
        curves[seam]      = bevel.IsoCurveChecked(0, 0.);
        if (!curves[seam] || !curves[end] || !curves[contact] ||
            !Simple(*curves[end], level, radius - setback, slack) ||
            !Simple(*curves[contact], high ? height - setback : setback, radius, slack)) {
            return false;
        }
        if (!high) {
            curves[seam] = curves[seam]->ReversedChecked();
        }
        const auto& directed = wall.loop_[high ? 0 : 2];
        const auto  forward  = high ? directed.ReversedChecked() : std::optional<Curve>{};
        if (high && !forward) {
            return false;
        }
        const auto gap =
            RailZone::Check(wall.surface_, *curves[contact], high ? *forward : directed, slack);
        if (!gap) {
            return false;
        }
        bounds[ring]           = gap->bound_;
        g.gap_                 = std::max(g.gap_, gap->bound_);
        g.tolerances_[contact] = gap->zone_;
    }
    return std::ranges::all_of(curves, [](const auto& c) { return c.has_value(); });
}

/**
 * @brief Installs complete loops using signed one-based edge numbers in axial order.
 * @param shell Candidate incidence.
 * @param g Shared support tables.
 * @param trims Directed UV curves indexed by use.
 * @param face Source face whose supports are transferred.
 * @param chain Signed edge identifiers.
 * @param bounds Separation limits on wall rings, absent on exact lifts.
 * @return False if an edge direction is repeated or an endpoint is invalid.
 */
bool Attach(
    Boundary&                  shell,
    TrimGeometry&              g,
    std::vector<Curve>&        trims,
    RimFace&                   face,
    std::initializer_list<int> chain,
    std::span<const double>    bounds = {}) {
    const Index id    = Index(shell.faces_.size());
    const Index first = Index(shell.uses_.size());
    const Index count = Index(chain.size());
    if (face.loop_.size() != count) {
        return false;
    }
    const auto* plane = std::get_if<PlaneForm>(face.surface_.Form());
    shell.faces_.push_back({plane ? *plane : PlaneForm{}, id, 1});
    shell.loops_.push_back({id, first, count});
    g.surfaces_.push_back(std::move(face.surface_));
    for (const auto signedEdge : chain) {
        const Index edge    = Index(std::abs(signedEdge) - 1);
        const Index index   = Index(shell.uses_.size());
        const bool  reverse = signedEdge < 0;
        auto&       pair    = shell.edges_[edge];
        if (pair[reverse] != kNone) {
            return false;
        }
        pair[reverse]    = index;
        const Index twin = pair[!reverse];
        if (twin != kNone) {
            shell.uses_[twin].twin_ = index;
        }
        auto&      trim = face.loop_[index - first];
        const auto uv   = trim.Point(trim.Space().Range().x);
        if (!uv) {
            return false;
        }
        const auto& curve      = *g.curves_[edge];
        const bool  descending = curve.Controls().front().z > curve.Controls().back().z;
        const Index vertex     = edge / 2 + ((edge % 2) && descending != reverse);
        const Index next       = index + 1 == first + count ? first : index + 1;
        shell.uses_.push_back({vertex, edge, id, next, twin, glm::dvec2(*uv)});
        if (!bounds.empty() && !(edge % 2)) {
            g.maps_[index].gap_ = bounds[edge / 2];
        }
        trims.push_back(std::move(trim));
    }
    return true;
}

/**
 * @brief Derives the centroidal integrals from the native volume moments.
 * @param data Candidate shell.
 * @param sums Ordered material and face properties.
 * @return True if all trimmed areas and diagonal moments are positive.
 */
bool Measure(BodyData& data, const RimProperties& sums) {
    const auto& total = sums.total_;
    const auto  c     = *sums.Centroid();
    auto        mass  = std::make_unique<PatchMass>();
    mass->areas_.reserve(sums.faces_.size());
    for (const auto& f : sums.faces_) {
        if (!(f.area_ > 0.)) {
            return false;
        }
        mass->areas_.push_back(f.area_);
    }
    mass->squares_ = total.moments_[5] - total.volume_ * c * c;
    mass->products_ =
        total.moments_[6] - total.volume_ * glm::dvec3(c.y * c.z, c.z * c.x, c.x * c.y);
    for (int i = 0; i < 3; ++i) {
        if (!(mass->squares_[i] > 0. && std::isfinite(mass->squares_[i]) &&
              std::isfinite(mass->products_[i]))) {
            return false;
        }
    }
    data.patch_mass_ = std::move(mass);
    data.volume_     = total.volume_;
    data.area_       = total.area_;
    data.centroid_   = c;
    return true;
}

}

/**
 * @brief Builds a single closed periodic component with two uses per spatial curve.
 * @param radius Stock radius.
 * @param height Axial extent.
 * @param lower Bottom setback.
 * @param upper Top setback.
 * @return Verified local shell, or an invalid snapshot on failure.
 */
Body PeriodicTurn::Chamfer(double radius, double height, double lower, double upper) {
    const double side  = std::max(2. * radius, height);
    const double slack = 2048. * std::numeric_limits<double>::epsilon() * std::max(1., side);
    if (!(slack < 1.e-5 && height - upper - lower > slack &&
          radius - std::max(lower, upper) > slack && (lower == 0. || lower > slack) &&
          (upper == 0. || upper > slack))) {
        return {};
    }
    auto faces = RimFace::Build(radius, height, lower, upper);
    if (!faces) {
        return {};
    }
    auto                  data  = std::make_shared<BodyData>();
    auto                  g     = std::make_shared<TrimGeometry>();
    auto&                 shell = data->shell_;
    auto&                 f     = *faces;
    const Index           n     = Index(f.size() - 1);
    const Index           edges = n * 2 - 1;
    const glm::dvec4      stock{radius, height, lower, upper};
    std::array<double, 4> bounds{};
    g->curves_.resize(edges);
    g->tolerances_.assign(edges, 4.e-5);
    if (!Rings(*g, f, stock, bounds, slack)) {
        return Body(BodyStatus::PRECISION);
    }
    const auto sums = MeasureRims(f, side * side / 100.);
    if (!sums || !Measure(*data, *sums)) {
        return Body(BodyStatus::PRECISION);
    }

    auto turn    = std::shared_ptr<PeriodicTurn>(new PeriodicTurn({}, data));
    turn->stock_ = stock;
    auto& trims  = turn->trims_;
    trims.reserve(2 * edges);
    shell.vertices_.reserve(n);
    for (Index i = 0; i < n; ++i) {
        shell.vertices_.emplace_back(g->curves_[2 * i]->Controls().front());
    }
    shell.edges_.assign(edges, glm::uvec2(kNone));
    shell.faces_.reserve(f.size());
    shell.loops_.reserve(f.size());
    shell.uses_.reserve(2 * edges);
    g->surfaces_.reserve(f.size());
    g->reversed_.resize(f.size());
    g->maps_.resize(2 * edges);
    g->sides_.assign(2 * edges, 8);
    g->transverse_.resize(2 * edges);

    const int wall = lower > 0. ? 3 : 1;
    const int top  = int(edges);
    if (upper == 0.) {
        std::rotate(f[0].loop_.begin(), f[0].loop_.begin() + 2, f[0].loop_.end());
        if (!Attach(shell, *g, trims, f[0], {wall, wall + 1, -wall - 2, -wall - 1}, bounds) ||
            !Attach(shell, *g, trims, f[1], {top}) || !Attach(shell, *g, trims, f[2], {-1})) {
            return Body(BodyStatus::TOPOLOGY);
        }
    } else if (
        !Attach(shell, *g, trims, f[0], {-1}) ||
        !Attach(shell, *g, trims, f[1], {-wall - 2, -wall - 1, wall, wall + 1}, bounds) ||
        !Attach(shell, *g, trims, f[2], {top})) {
        return Body(BodyStatus::TOPOLOGY);
    }
    if ((lower > 0. && !Attach(shell, *g, trims, f[3], {1, -2, -3, 2})) ||
        (upper > 0. && !Attach(shell, *g, trims, f.back(), {top - 2, top - 1, -top, 1 - top}))) {
        return Body(BodyStatus::TOPOLOGY);
    }
    g->turn_        = std::move(turn);
    shell.geometry_ = std::move(g);
    if (!shell.Check()) {
        return Body(BodyStatus::TOPOLOGY);
    }
    return Body(std::move(data));
}

}
