/**
 * @file trim-join.cc
 * @brief Recovers a common trim endpoint on the chart reached from the exterior.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "patch-shell.h"
#include "solid/surface/projector.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace Detail {
namespace {
using Point = glm::dvec3;

/**
 * @brief A finite exterior probe ending at the nearest preferred edge sample.
 */
struct Probe {
    /**
     * @brief World position at the positive corner of the expanded box and the target.
     */
    Point start_{}, target_{};
};

/**
 * @brief Estimates the healer's working tolerance from the longest edge.
 * @param shell Closed incidence with all edge curves bound.
 * @return Absolute tolerance in model units, or zero when evaluation fails.
 */
double WorkingTolerance(const Boundary& shell) noexcept {
    double size = 0.;
    for (unsigned e = 0; e < shell.edges_.size(); ++e) {
        const bool     curved    = shell.geometry_->curves_[e].has_value();
        const unsigned intervals = curved ? 4 : 1;
        auto           last      = shell.EdgePoint(e, 0.);
        double         length    = 0.;
        for (unsigned i = 1; i <= intervals; ++i) {
            const auto next = shell.EdgePoint(e, double(i) / intervals);
            if (!last || !next) {
                return 0.;
            }
            length += glm::distance(*last, *next);
            last = next;
        }
        size = std::max(size, length);
    }
    if (!(size > 0. && std::isfinite(size))) {
        return 0.;
    }
    if (size > 5e-5 && size <= 5e6) {
        if (size <= .5) {
            return size <= .005 ? 1e-7 : 1e-6;
        }
        return size <= 500. ? 1e-5 : size <= 50000. ? 1e-4 : 1e-3;
    }
    return 1e-5 * std::pow(10., std::floor(.5 * std::log10(size)));
}

/**
 * @brief Checks the healer's loop-corner contribution to an edge's working tolerance.
 * @param shell Shell before the exterior query.
 * @param use Directed edge ending at the corner to test.
 * @param zone Working tolerance in world units.
 * @return True when half the physical gap with the 1.1 gain still permits the first pass.
 */
bool IsCloseCorner(const Boundary& shell, unsigned use, double zone) noexcept {
    const auto& u    = shell.uses_[use];
    const auto& next = shell.uses_[u.next_];
    const auto  face = shell.loops_[u.loop_].face_;
    const auto  end  = shell.TrimPoint(use, 1.);
    if (!end) {
        return false;
    }
    const auto a = shell.FacePoint(face, *end), b = shell.FacePoint(face, next.uv_);
    return a && b && .55 * glm::distance(*a, *b) <= 1.01 * zone;
}

/**
 * @brief Checks a potential first-pass ray target against one incident surface.
 * @details The healer samples at least twenty positions and includes the ends and
 * middle of each spline span. A gap above the working tolerance increases the edge
 * tolerance by at least the 1.1 gap gain, excluding it from the first pass.
 * @param shell Trimmed shell before any endpoint joins.
 * @param use Directed index on the support.
 * @param zone Absolute working tolerance.
 * @return True if the support stays within the working tolerance at all stations.
 */
bool IsClose(const Boundary& shell, unsigned use, double zone) {
    const auto& g        = *shell.geometry_;
    const auto& u        = shell.uses_[use];
    const auto& loop     = shell.loops_[u.loop_];
    const auto  previous = use == loop.first_ ? loop.first_ + loop.size_ - 1 : use - 1;
    if (!IsCloseCorner(shell, previous, zone) || !IsCloseCorner(shell, use, zone)) {
        return false;
    }
    if (g.maps_[use].gap_ <= zone) {
        return true;
    }
    const auto&                     surface = g.surfaces_[shell.loops_[u.loop_].face_];
    const auto&                     curve   = g.curves_[u.edge_];
    const bool                      forward = shell.edges_[u.edge_].x == use;
    std::optional<SurfaceProjector> projector;
    const auto                      fits = [&](double f) {
        const auto p  = shell.EdgePoint(u.edge_, f);
        const auto uv = shell.TrimPoint(use, forward ? f : 1. - f);
        if (!p || !uv) {
            return false;
        }
        const auto q = surface.Point(uv->x, uv->y);
        if (q && glm::distance(*p, *q) <= zone) {
            return true;
        }

        /*
         * Projection measures the gap to the whole support. The stored trim can be
         * further away, especially when a singular endpoint has several UV images.
         */
        if (!projector) {
            projector.emplace(surface);
        }
        const auto at = projector->Project(*p, std::numeric_limits<double>::max(), *uv);
        const auto foot = at ? surface.Point(at->x, at->y) : std::nullopt;
        return foot && glm::distance(*p, *foot) <= zone;
    };
    if (!curve) {
        for (unsigned i = 0; i < 20; ++i) {
            if (!fits(i / 19.)) {
                return false;
            }
        }
        return true;
    }

    /*
     * Repeated knots contribute a single station. Each interval has an even
     * number of steps and shares its start with the preceding interval.
     */
    const auto knots = curve->Space().Knots();
    const auto range = curve->Space().Range();
    unsigned   spans = 0;
    for (std::size_t i = 1; i < knots.size(); ++i) {
        spans += knots[i] > knots[i - 1];
    }
    if (!spans || !fits(0.)) {
        return false;
    }
    const auto steps = 2 * ((10 + spans - 1) / spans);
    for (std::size_t i = 1; i < knots.size(); ++i) {
        if (knots[i] == knots[i - 1]) {
            continue;
        }
        for (unsigned j = 1; j <= steps; ++j) {
            const auto t = std::lerp(knots[i - 1], knots[i], double(j) / steps);
            if (!fits((t - range.x) / (range.y - range.x))) {
                return false;
            }
        }
    }
    return true;
}

/**
 * @brief Selects the exterior ray in the same edge and parameter order as SolidCore.
 * @details Supported patches have distinct endpoints and no periodic seams or
 * intersection approximations. Prefer ordinary edges over those with a large gap.
 * @param shell Connected shell with the initial UV correspondences.
 * @return Source and target, empty when a sample cannot be evaluated.
 */
std::optional<Probe> Exterior(const Boundary& shell) {
    const double zone = WorkingTolerance(shell);
    if (!(zone > 0.)) {
        return {};
    }
    auto       lo = shell.vertices_.front(), hi = lo;
    const auto extend = [&](const auto& controls) {
        for (const auto& p : controls) {
            lo = glm::min(lo, Point(p) / p.w);
            hi = glm::max(hi, Point(p) / p.w);
        }
    };
    for (const auto& p : shell.vertices_) {
        lo = glm::min(lo, p);
        hi = glm::max(hi, p);
    }
    const auto& g = *shell.geometry_;
    for (const auto& surface : g.surfaces_) {
        if (const auto* net = std::get_if<Tensor>(surface.Form())) {
            extend(net->controls_);
        }
    }
    for (const auto& curve : g.curves_) {
        if (curve) {
            extend(curve->Controls());
        }
    }

    /*
     * Test the more costly support distance only when the candidate improves
     * the current best. A later wide-gap edge cannot displace a regular target.
     */
    Probe  probe{hi + .5 * (hi - lo)};
    bool   regular = false;
    double best    = std::numeric_limits<double>::infinity();
    for (unsigned e = 0; e < shell.edges_.size(); ++e) {
        Point  target{};
        double distance = std::numeric_limits<double>::infinity();
        for (const double t : {.12345, .34567, .56789, .78912, .86571}) {
            const auto p = shell.EdgePoint(e, t);
            if (!p) {
                return {};
            }
            const auto   delta   = *p - probe.start_;
            const double squared = glm::dot(delta, delta);
            if (squared < distance) {
                target   = *p;
                distance = squared;
            }
        }
        if (regular && distance >= best) {
            continue;
        }
        const auto edge  = shell.edges_[e];
        const bool close = IsClose(shell, edge.x, zone) && IsClose(shell, edge.y, zone);
        if ((close && !regular) || (close == regular && distance < best)) {
            regular       = close;
            probe.target_ = target;
            best          = distance;
        }
    }
    if (!(best > 0. && std::isfinite(best))) {
        return {};
    }
    return probe;
}

/**
 * @brief Tests whether the exterior segment can reach a displaced trim's patch.
 * @param probe First exterior ray up to the aimed spatial edge.
 * @param net Positive-weight tensor chart.
 * @param gap Maximum distance of the spatial edges from the patch.
 * @return True if the segment enters the expanded control box.
 */
bool Visits(const Probe& probe, const Tensor& net, double gap) noexcept {
    auto lo = Point(net.controls_.front()) / net.controls_.front().w, hi = lo;
    for (const auto& p : net.controls_) {
        lo = glm::min(lo, Point(p) / p.w);
        hi = glm::max(hi, Point(p) / p.w);
    }
    double enter = 0., leave = 1.;
    for (int i = 0; i < 3; ++i) {
        const auto delta = probe.target_[i] - probe.start_[i];
        const auto a = lo[i] - gap - probe.start_[i], b = hi[i] + gap - probe.start_[i];
        if (delta == 0.) {
            if (a > 0. || b < 0.) {
                return false;
            }
            continue;
        }
        enter = std::max(enter, (delta > 0. ? a : b) / delta);
        leave = std::min(leave, (delta > 0. ? b : a) / delta);
        if (enter > leave) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Bounds the entire strip traversed by an inclined trim when a corner closes.
 * @details Positive separable weights, checked by the shell audit, make every
 * intermediate iso-curve a convex combination of rows with the same along-edge
 * basis. Bound each row against the natural rim before accepting a linear UV join.
 * @param surface Valid positive-weight tensor patch.
 * @param axis Fixed-coordinate axis of the original iso-curve.
 * @param rim Natural parameter at this edge.
 * @param offset Projected coordinate at the unmodified end.
 * @param allowance Remaining spatial error after accounting for the natural boundary.
 * @return True if the complete strip is within the reserved tolerance.
 */
bool WithinStrip(
    const Surface& surface,
    unsigned       axis,
    double         rim,
    double         offset,
    double         allowance) {
    const auto  band = surface.Segment(axis, std::min(rim, offset), std::max(rim, offset));
    const auto* net  = std::get_if<Tensor>(band.Form());
    if (!net || !(allowance >= 0.)) {
        return false;
    }
    const auto nu = net->basis_[0].Count(), nv = net->basis_[1].Count();
    const auto fixed = rim < offset ? 0u : (axis ? nv : nu) - 1;
    for (unsigned j = 0; j < nv; ++j) {
        for (unsigned i = 0; i < nu; ++i) {
            const auto& p = net->controls_[j * nu + i];
            const auto& q = net->controls_[axis ? fixed * nu + i : j * nu + fixed];
            if (!(glm::distance(Point(p) / p.w, Point(q) / q.w) <= allowance)) {
                return false;
            }
        }
    }
    return true;
}
}

/**
 * @brief Joins the regular end of a short displaced trim without bridging a collapsed side.
 * @details The exterior query can request a fresh UV loop on a visited chart. Only
 * a small separation at an exact common corner may be closed. The pole keeps its
 * distinct native coordinates.
 * @param shell Candidate incidence, including the initial projected endpoints.
 * @param geometry Mutable trim correspondence prior to publication.
 * @return True when the active trims remain within the accepted edge tolerances.
 */
bool JoinExteriorTrim(Boundary& shell, TrimGeometry& geometry) {
    std::optional<Probe> exterior;
    bool                 queried = false;
    for (unsigned id = 0; id < shell.uses_.size(); ++id) {
        const auto side = geometry.sides_[id];
        if (side >= 4) {
            continue;
        }
        auto&       u       = shell.uses_[id];
        const auto  face    = shell.loops_[u.loop_].face_;
        const auto& surface = geometry.surfaces_[face];
        if (geometry.Band(face) || std::get_if<AxialForm>(surface.Form())) {
            continue;
        }
        const auto& net   = std::get<Tensor>(*surface.Form());
        const auto  axis  = side < 2 ? 1 : 0;
        const auto  fixed = net.basis_[axis].Range()[side % 2];
        auto&       ends  = geometry.transverse_[id];
        if (ends.x == fixed) {
            continue;
        }
        if (!queried) {
            exterior = Exterior(shell);
            queried  = true;
        }
        const auto range = net.basis_[1 - axis].Range();
        const auto width = net.basis_[axis].Range();
        const auto shift = std::abs(fixed - ends.x);
        if (shift > .05 * std::min(range.y - range.x, width.y - width.x)) {
            return false;
        }
        if (!exterior || !Visits(*exterior, net, geometry.gap_)) {
            continue;
        }
        const auto allowance = geometry.tolerances_[u.edge_] - geometry.maps_[id].gap_;
        if (!WithinStrip(surface, axis, fixed, ends.x, allowance)) {
            return false;
        }
        for (int end = 0; end < 2; ++end) {
            const auto uv     = SideUV(net, side, range[end]);
            const bool start  = u.uv_[1 - axis] == range[end];
            const auto vertex = shell.vertices_[start ? u.vertex_ : shell.uses_[u.next_].vertex_];
            const auto jet    = surface.Jet(uv.x, uv.y, 1);
            if (!jet || !jet->Normal() ||
                !(glm::length(jet->point_ - vertex) <= geometry.tolerances_[u.edge_])) {
                continue;
            }
            const auto tangent = axis ? jet->dv_ : jet->du_;
            if (glm::length(tangent) * (width.y - width.x) <= geometry.tolerances_[u.edge_]) {
                continue;
            }
            ends[end] = fixed;
            if (start) {
                u.uv_[axis] = fixed;
            }
        }
    }
    return true;
}
}

}
