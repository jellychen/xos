/**
 * @file weld-section.cc
 * @brief Closes small gaps between analytic section pieces without moving arc ends.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "axial-piece.h"
#include "solid/nurbs/homogeneous.h"

#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {
using Point = glm::dvec3;

/**
 * @brief Returns the midpoint between the closest points on two supporting lines.
 * @param a First segment.
 * @param b Second segment.
 * @return Midpoint for resolved directions or no value.
 */
std::optional<Point> Meeting(const AxialPiece& a, const AxialPiece& b) {
    const auto d = a.end_ - a.start_, e = b.end_ - b.start_, w = a.start_ - b.start_;
    const auto dd = glm::dot(d, d), de = glm::dot(d, e), ee = glm::dot(e, e);
    const auto delta = dd * ee - de * de;
    if (!(std::isfinite(delta) && delta > 1.e-12 * dd * ee)) {
        return {};
    }
    const auto dw = glm::dot(d, w), ew = glm::dot(e, w);
    const auto p   = a.start_ + d * ((de * ew - ee * dw) / delta);
    const auto q   = b.start_ + e * ((dd * ew - de * dw) / delta);
    const auto mid = (p + q) * .5;
    return Detail::Finite(mid) ? std::optional(mid) : std::nullopt;
}

/**
 * @brief Chooses the first arc end, then the first nearby line intersection, then the seed.
 * @param pieces Original traversal with earlier groups already welded.
 * @param run Indices of points in the current group.
 * @param seed Initial group point.
 * @param gap Maximum allowed separation.
 * @return World-space target.
 */
Point Target(
    std::span<const AxialPiece>  pieces,
    std::span<const std::size_t> run,
    Point                        seed,
    double                       gap) {
    for (auto i : run) {
        const auto& piece = pieces[i / 2];
        if (piece.kind_ == AxialPieceKind::ARC) {
            return i % 2 ? piece.end_ : piece.start_;
        }
    }
    for (std::size_t i = 0; i < run.size(); ++i) {
        for (std::size_t j = i + 1; j < run.size(); ++j) {
            auto mid = Meeting(pieces[run[i] / 2], pieces[run[j] / 2]);
            if (mid) {
                if (glm::distance(*mid, seed) <= gap) {
                    return *mid;
                }
                break;
            }
        }
    }
    return seed;
}
}

/**
 * @brief Welds nearby line ends to arc ends or the first eligible line intersection.
 * @param pieces Section pieces in traversal order.
 * @param recordTolerance Positive record tolerance in model units.
 */
void WeldSectionEnds(std::span<AxialPiece> pieces, double recordTolerance) {
    const auto gap = 16. * recordTolerance;
    if (!(gap > 0. && std::isfinite(gap))) {
        return;
    }
    for (const auto& p : pieces) {
        if (p.kind_ != AxialPieceKind::CIRCLE &&
            (!Detail::Finite(p.start_) || !Detail::Finite(p.end_))) {
            return;
        }
        if (p.kind_ != AxialPieceKind::LINE && !Detail::Finite(p.centre_)) {
            return;
        }
        if (p.kind_ == AxialPieceKind::CIRCLE && !std::isfinite(p.radius_)) {
            return;
        }
    }
    std::vector<unsigned char> taken(pieces.size() * 2);
    std::vector<std::size_t>   run;
    const auto                 at = [&](std::size_t i) -> Point& {
        return i % 2 ? pieces[i / 2].end_ : pieces[i / 2].start_;
    };
    for (std::size_t i = 0; i < taken.size(); ++i) {
        if (taken[i] || pieces[i / 2].kind_ == AxialPieceKind::CIRCLE) {
            continue;
        }
        const auto seed = at(i);
        run.clear();
        for (auto j = i; j < taken.size(); ++j) {
            if (!taken[j] && pieces[j / 2].kind_ != AxialPieceKind::CIRCLE &&
                glm::distance(at(j), seed) <= gap) {
                taken[j] = 1;
                run.push_back(j);
            }
        }
        if (run.size() < 2) {
            continue;
        }
        const auto target = Target(pieces, run, seed, gap);
        for (auto j : run) {
            if (pieces[j / 2].kind_ == AxialPieceKind::LINE && at(j ^ 1) != target) {
                at(j) = target;
            }
        }
    }
}

}
