/**
 * @file trim-band.cc
 * @brief Certifies circular subarcs and ordered fitted rails on a revolved fillet.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "trim-band.h"
#include "wall-trim.h"
#include "solid/surface/projector.h"
#include "solid/surface/revolved-patch.h"
#include "solid/surface/trim-gap.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Inverts the half-angle parameterization of each quadratic circular span.
 * @param net Verified rational support.
 * @param side Rim or rail role.
 * @param edge Spatial edge.
 * @param t Spatial parameter.
 * @return UV coordinates within the bounded sector.
 */
std::optional<glm::dvec2>
TrimBand::Point(const Tensor& net, unsigned side, const Curve& edge, double t) const noexcept {
    if (side >= 2) {
        return side < 4 && rails_[side - 2] ? rails_[side - 2]->Point(t) : std::nullopt;
    }
    const auto p = edge.Point(t);
    if (!p) {
        return {};
    }
    const auto  d     = *p - frame_.origin_;
    double      angle = std::atan2(glm::dot(d, frame_.dv_), glm::dot(d, frame_.du_));
    const auto& basis = net.basis_[0];
    const auto  knots = basis.Knots();
    if (basis.Degree() != 2 || net.controls_.size() < basis.Count() || angle < -1e-10) {
        return {};
    }
    for (std::size_t i = 0; i + 2 < basis.Count(); i += 2) {
        const auto half = std::acos(net.controls_[i + 1].w / net.controls_[0].w);
        if (angle <= 2. * half + 1e-10) {
            const auto h = std::clamp(.5 * angle, 0., half);
            const auto x = std::sin(h);
            const auto u = std::lerp(knots[i + 2], knots[i + 3], x / (x + std::sin(half - h)));
            if (!std::isfinite(u)) {
                return {};
            }
            return glm::dvec2{u, net.basis_[1].Range()[side]};
        }
        angle -= 2. * half;
    }
    return {};
}

/**
 * @brief Compares both immutable charts after a topology rebuild.
 * @param other Rebuilt band.
 * @return Exact chart and fit equality.
 */
bool TrimBand::Matches(const TrimBand& other) const noexcept {
    if (frame_.origin_ != other.frame_.origin_ || frame_.du_ != other.frame_.du_ ||
        frame_.dv_ != other.frame_.dv_ || rise_ != other.rise_ || radius_ != other.radius_ ||
        uses_ != other.uses_) {
        return false;
    }
    for (unsigned i = 0; i < 2; ++i) {
        const auto& a = rails_[i];
        const auto& b = other.rails_[i];
        if (!a || !b || a->Range() != b->Range() ||
            !std::ranges::equal(a->Controls(), b->Controls())) {
            return false;
        }
    }
    return true;
}

namespace {
/**
 * @brief Recovers a quarter meridian without extending the support across its axis.
 * @param surface Candidate circular tensor with angular U.
 * @param net Tensor control data.
 * @param band Receives the frame and dimensions.
 * @param epsilon Spatial resolution.
 * @return True when every meridian has the same verified circular law.
 */
bool Quarter(const Surface& surface, const Tensor& net, TrimBand& band, double epsilon) {
    if (net.basis_[1].Count() != 3 || net.basis_[1].Degree() != 2) {
        return false;
    }
    const auto patch = RecognizeRevolution(surface);
    if (!patch || !patch->turn_.swap_ || patch->sweep_ > std::numbers::pi) {
        return false;
    }
    const auto& turn  = patch->turn_;
    const auto  poles = turn.profile_.Controls();
    const auto  at   = [&](unsigned i) { return glm::dvec3(poles[i]) / poles[i].w - turn.origin_; };
    const auto  x    = glm::normalize(at(0));
    band.frame_      = {turn.origin_, x, glm::cross(turn.axis_, x)};
    band.rise_       = glm::dot(at(2), turn.axis_);
    band.radius_     = glm::dot(at(2), x);
    const auto outer = band.radius_ + std::abs(band.rise_);
    return band.radius_ > epsilon && std::abs(band.rise_) > epsilon &&
           glm::length(at(0) - outer * x) <= epsilon &&
           glm::length(at(1) - outer * x - band.rise_ * turn.axis_) <= epsilon &&
           std::abs(poles[1].w / poles[0].w - std::sqrt(.5)) <= 1e-12 &&
           std::abs(poles[2].w / poles[0].w - 1.) <= 1e-12;
}

/**
 * @brief Checks that positive cubic blending cannot reverse height or cross the other rail.
 * @param curve Candidate UV rail.
 * @param forward Increasing V in edge order.
 * @param u Native sector bounds.
 * @param left True for the low-U half.
 * @return True for a graph strictly inside its half of the sector.
 */
bool Ordered(const TrimCurve& curve, bool forward, glm::dvec2 u, bool left) {
    const auto row = curve.Controls();
    for (std::size_t i = 0; i < row.size(); ++i) {
        const auto p = row[i];
        if (!(p.x >= u.x && p.x <= u.y && (left ? 2. * p.x < u.x + u.y : 2. * p.x > u.x + u.y))) {
            return false;
        }
        if (i && !((forward ? 1. : -1.) * (p.y - row[i - 1].y) > 0.)) {
            return false;
        }
    }
    return true;
}
}

/**
 * @brief Restricts circle endpoint repair to the junction of two certified subarcs.
 * @param shell Complete incidence.
 * @param pair Edge use indices.
 * @param vertex Index of the misplaced endpoint.
 * @param gap Spatial distance in millimeters.
 * @return True for a bounded displacement at the small rim of a fitted band.
 */
bool BandCorner(const Boundary& shell, glm::uvec2 pair, unsigned vertex, double gap) noexcept {
    const auto& g = *shell.geometry_;
    if (g.bands_.empty() || !(gap <= .00005)) {
        return false;
    }
    for (const auto id : {pair.x, pair.y}) {
        const auto& u    = shell.uses_[id];
        const auto& loop = shell.loops_[u.loop_];
        if (!std::get_if<PlaneForm>(g.surfaces_[loop.face_].Form())) {
            continue;
        }
        const auto previous = id == loop.first_ ? loop.first_ + loop.size_ - 1 : id - 1;
        const auto adjacent = u.vertex_ == vertex ? previous : u.next_;
        const auto mate     = [&](unsigned index) {
            const auto p = shell.edges_[shell.uses_[index].edge_];
            return p.x == index ? p.y : p.x;
        };
        const auto other = [&](unsigned index) -> const Loop& {
            return shell.loops_[shell.uses_[mate(index)].loop_];
        };
        const auto matches = [&](unsigned rim, unsigned profile) {
            const auto& neighbor = other(profile);
            return g.Band(other(rim).face_) && g.sides_[mate(rim)] == 1 && neighbor.size_ > 4 &&
                   g.surfaces_[neighbor.face_].CylinderSupport();
        };
        return matches(id, adjacent) || matches(adjacent, id);
    }
    return false;
}

/**
 * @brief Matches two cylindrical neighbors, binds their shared corners and bounds every fit.
 * @param shell Candidate half-edge structure.
 * @param g Mutable chart storage.
 * @param face Support index.
 * @param resolution Spatial resolution.
 * @return False for an unresolved or inconsistently oriented band.
 */
bool PrepareBand(Boundary& shell, TrimGeometry& g, unsigned face, double resolution) {
    const auto& loop = shell.loops_[shell.faces_[face].first_];
    if (loop.size_ != 4) {
        return true;
    }
    unsigned rails = 0;
    for (unsigned i = 0; i < 4; ++i) {
        const auto  id   = loop.first_ + i;
        const auto  e    = shell.uses_[id].edge_;
        const auto  pair = shell.edges_[e];
        const auto& mate = shell.loops_[shell.uses_[id == pair.x ? pair.y : pair.x].loop_];
        if (g.curves_[e] && g.curves_[e]->Space().Degree() == 3 && mate.size_ > 4 &&
            g.surfaces_[mate.face_].CylinderSupport()) {
            rails |= 1u << i;
        }
    }
    if (rails != 5 && rails != 10) {
        return true;
    }
    const auto& surface = g.surfaces_[face];
    const auto& net     = std::get<Tensor>(*surface.Form());
    auto        band    = std::make_shared<TrimBand>();
    if (!Quarter(surface, net, *band, resolution)) {
        return true;
    }
    const auto& frame = band->frame_;
    const auto  axis  = glm::cross(frame.du_, frame.dv_);
    const auto  first = rails == 5 ? 1u : 0u;
    const auto  z =
        glm::dot(shell.vertices_[shell.uses_[loop.first_ + first].vertex_] - frame.origin_, axis);
    const auto start = std::abs(z) < std::abs(z - band->rise_) ? first : first + 2;
    // U increases around the wide rim. Reversing the face reverses
    // traversal without changing the native roles of the four edges.
    constexpr std::array order{0u, 3u, 1u, 2u};
    for (unsigned i = 0; i < 4; ++i) {
        band->uses_[order[i]] = loop.first_ + (start + (g.reversed_[face] ? 3 : 1) * i) % 4;
    }

    std::array<std::array<glm::dvec2, 2>, 2> corners;
    const SurfaceProjector                   projector(surface);
    for (unsigned side = 0; side < 4; ++side) {
        const auto id  = band->uses_[side];
        auto&      use = shell.uses_[id];
        const auto e   = use.edge_;
        if (!g.curves_[e]) {
            return false;
        }
        const auto& edge     = *g.curves_[e];
        const auto  r        = edge.Space().Range();
        const bool  positive = (side == 0 || side == 3) != bool(g.reversed_[face]);
        const bool  forward  = positive == (shell.edges_[e].x == id);
        auto&       map      = g.maps_[id];
        if (side < 2) {
            const auto      radius = band->radius_ + (side ? 0. : std::abs(band->rise_));
            const AxialForm local{
                AxialKind::LINEAR,
                radius,
                radius,
                1.,
                frame.origin_ + double(side) * band->rise_ * axis,
                -frame.dv_,
                axis};
            if (!CheckRim(edge, local, forward, resolution, map.gap_)) {
                return false;
            }
            for (unsigned i = 0; i < 2; ++i) {
                const auto uv = band->Point(net, side, edge, r[forward ? i : 1 - i]);
                if (!uv) {
                    return false;
                }
                corners[i][side] = *uv;
            }
            g.tolerances_[e] = std::max(g.tolerances_[e], 3. * map.gap_);
        } else {
            auto ends = corners[side - 2];
            if (!forward) {
                std::swap(ends[0], ends[1]);
            }
            auto&      fit   = band->rails_[side - 2];
            const auto limit = std::min(1., .001 * std::min(band->radius_, std::abs(band->rise_)));
            fit              = projector.Fit(edge, limit, ends);
            if (!fit || !Ordered(*fit, forward, net.basis_[0].Range(), side == 2)) {
                return false;
            }
            const auto tol = fit->RecordTolerance(g.tolerances_[e]);
            if (!tol || *tol > limit) {
                return false;
            }
            const auto bound = BoundTrimGap(surface, edge, *fit, *tol);
            if (!bound) {
                return false;
            }
            map.gap_         = *bound;
            g.tolerances_[e] = *tol;
        }
        map.nodes_ = {
            {r.x, forward ? 0. : 1.},
            {r.y, forward ? 1. : 0.}
        };
        g.sides_[id] = static_cast<unsigned char>(side);
        g.gap_       = std::max(g.gap_, map.gap_);
        use.uv_ = side < 2 ? corners[positive ? 0 : 1][side] : corners[side - 2][positive ? 0 : 1];
    }
    if (g.bands_.empty()) {
        g.bands_.resize(shell.faces_.size());
    }
    g.bands_[face] = std::move(band);
    return true;
}

}
