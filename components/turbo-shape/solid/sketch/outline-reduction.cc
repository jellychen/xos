/**
 * @file outline-reduction.cc
 * @brief Reduces projected conic chains to lines, arcs and circles.
 * @details C++20 adaptation of SolidCore outline operations. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "outline.h"

#include "outline-math.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Outline {

namespace {

/**
 * @brief Converts a flat span into its sampled extent, including overshoot.
 * @param g Quadratic span.
 * @return A line or no value for an unresolved or nonflat chord.
 */
std::optional<PlanarLine> Flatten(const ProjectedConic& g) noexcept {
    const auto a = g.start_, b = g.end_;
    const auto unit = UnitBetween(a, b);
    if (!unit) {
        return {};
    }
    const double size = std::max(SketchDistance(a, b), SketchDistance(a, g.apex_));
    if (std::abs(Detail::Determinant(g.apex_ - a, *unit)) > 1.e-7 * (1. + size)) {
        return {};
    }

    double low = 0., high = 0.;
    for (int i = 0; i <= 64; ++i) {
        const double s = glm::dot(Detail::Sample(g, i / 64.) - a, *unit);
        low            = std::min(low, s);
        high           = std::max(high, s);
    }
    return PlanarLine{a + *unit * low, a + *unit * high};
}

/**
 * @brief Recognizes equal tangent lengths with a compatible rational weight.
 * @param g Candidate circular conic.
 * @param sweep Receives the recovered turn angle on success.
 * @return The line, circular arc or original quadratic.
 */
Piece Reduce(const ProjectedConic& g, double& sweep) noexcept {
    if (auto line = Flatten(g)) {
        return *line;
    }
    const auto   a = g.start_, b = g.end_, p = g.apex_;
    const double w  = g.rho_ / (1. - g.rho_);
    const double la = SketchDistance(a, p), lb = SketchDistance(b, p), lc = SketchDistance(a, b);
    if (!(w > 0. && w < 1. && lc > 0. && la > 0.) ||
        std::abs(la - lb) > 1.e-9 * std::max({la, lb, lc}) ||
        std::abs(glm::dot(p - a, b - a) / (la * lc) - w) > 1.e-9) {
        return g;
    }
    const auto m = (a + b) * .5, c = m + (m - p) * (w * w / (1. - w * w));
    sweep = 2. * std::acos(w);
    return Detail::Determinant(p - a, b - a) > 0. ? Arc{c, a, b} : Arc{c, b, a};
}

/**
 * @brief Extends the current arc at either of its ends.
 * @param a Accumulated arc.
 * @param b Candidate adjacency.
 * @return True when both the center and a directed joint match.
 */
bool Join(Arc& a, const Arc& b) noexcept {
    const double gap = 1.e-9 * (1. + SketchDistance(a.center_, a.start_));
    if (!(SketchDistance(a.center_, b.center_) <= gap)) {
        return false;
    }
    if (SketchDistance(a.end_, b.start_) <= gap) {
        a.end_ = b.end_;
        return true;
    }
    if (SketchDistance(a.start_, b.end_) <= gap) {
        a.start_ = b.start_;
        return true;
    }
    return false;
}

/**
 * @brief Closes only long arc chains so short arcs cannot become full circles.
 * @param out Emitted primitives including the last unfinalized arc.
 * @param turn Sweep accumulated for the last primitive.
 */
void Close(std::vector<Piece>& out, double turn) noexcept {
    if (!(turn > std::numbers::pi) || out.empty()) {
        return;
    }
    if (auto* a = std::get_if<Arc>(&out.back())) {
        const double r = SketchDistance(a->center_, a->start_);
        if (SketchDistance(a->start_, a->end_) <= 1.e-9 * (1. + r)) {
            out.back() = SketchCircle{a->center_, r};
        }
    }
}

/**
 * @brief Validates every span before emitting anything from a quadratic net.
 * @param net Open spline candidate.
 * @param emit Sink receiving each quadratic in order.
 * @return False if the whole net must be retained unmodified.
 */
template <class Sink>
bool Expand(const Spline& net, Sink emit) {
    const auto& p     = net.points_;
    const auto  count = p.size();
    if (!net.control_ || net.degree_ != 2 || net.periodic_ || !net.nurbs_ || count < 3 ||
        count % 2 == 0) {
        return false;
    }
    const auto& [k, w] = *net.nurbs_;
    if (w.size() != count || k.size() != count + 3 || k[0] != k[1] || k[1] != k[2] ||
        k[count] != k[count + 1] || k[count + 1] != k[count + 2]) {
        return false;
    }
    const auto shoulder = [&](std::size_t i) {
        const double weight = w[i + 1] / std::sqrt(w[i] * w[i + 2]);
        return weight / (1. + weight);
    };
    for (std::size_t i = 0; i + 2 < count; i += 2) {
        if ((i > 0 && k[i + 1] != k[i + 2]) || !(w[i] > 0. && w[i + 2] > 0.)) {
            return false;
        }
        const double rho = shoulder(i);
        if (!(rho > 0. && rho < 1. - 1.e-6)) {
            return false;
        }
    }
    for (std::size_t i = 0; i + 2 < count; i += 2) {
        emit(ProjectedConic{p[i], p[i + 1], p[i + 2], shoulder(i)});
    }
    return true;
}

/**
 * @brief Streams adjacent conics with a single pending arc accumulator.
 * @param pieces Owned geometry.
 * @param stretch Whether to split control nets and skip isolated points.
 * @return Reduced primitives in their original order.
 */
std::vector<Piece> Tidy(std::vector<Piece> pieces, bool stretch) {
    std::vector<Piece> out;
    out.reserve(pieces.size());
    double     accumulated = 0.;
    const auto emit        = [&](Piece piece) {
        double sweep = 0.;
        if (const auto* g = std::get_if<ProjectedConic>(&piece)) {
            piece = Reduce(*g, sweep);
        } else if (const auto* a = std::get_if<Arc>(&piece)) {
            sweep = Detail::Sweep(*a);
        }
        if (!out.empty()) {
            auto*       a = std::get_if<Arc>(&out.back());
            const auto* b = std::get_if<Arc>(&piece);
            if (a && b && Join(*a, *b)) {
                accumulated += sweep;
                return;
            }
            Close(out, accumulated);
        }
        accumulated = sweep;
        out.push_back(std::move(piece));
    };
    for (auto& piece : pieces) {
        if (stretch) {
            if (std::holds_alternative<glm::dvec2>(piece)) {
                continue;
            }
            if (auto* net = std::get_if<Spline>(&piece); net && Expand(*net, emit)) {
                continue;
            }
        }
        emit(std::move(piece));
    }
    Close(out, accumulated);
    return out;
}

}

/**
 * @brief Simplifies a projected stretch, splitting eligible quadratic nets and omitting points.
 * @param pieces Projected geometry in traversal order.
 * @return Reduced segments, preserving unsplittable nets.
 */
std::vector<Piece> TidyStretch(std::vector<Piece> pieces) {
    return Tidy(std::move(pieces), true);
}

/**
 * @brief Simplifies a silhouette without expanding nets or dropping points.
 * @param pieces Projected geometry in traversal order.
 * @return Simplified geometry with adjacent circular arcs joined.
 */
std::vector<Piece> TidySilhouette(std::vector<Piece> pieces) {
    return Tidy(std::move(pieces), false);
}

}
