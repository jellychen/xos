/**
 * @file outline-union.cc
 * @brief Merges coincident strokes in stable drawing order.
 * @details C++20 adaptation of SolidCore outline operations. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "outline.h"

#include "outline-math.h"

#include <algorithm>
#include <cmath>
#include <compare>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Outline {

namespace {

using Point = glm::dvec2;

/**
 * @brief Compares like primitives, preserving orientation where required.
 * @param kept Earlier candidate.
 * @param next New element.
 * @param tolerance Linear distance threshold.
 * @return Whether the new primitive can be discarded.
 */
bool Duplicate(const Piece& kept, const Piece& next, double tolerance) noexcept {
    if (kept.index() != next.index()) {
        return false;
    }
    const auto same = [=](Point p, Point q) { return SketchDistance(p, q) <= tolerance; };
    if (const auto* a = std::get_if<SketchCircle>(&kept)) {
        const auto& b = std::get<SketchCircle>(next);
        return same(a->center_, b.center_) && std::abs(a->radius_ - b.radius_) <= tolerance;
    }
    if (const auto* a = std::get_if<Arc>(&kept)) {
        const auto& b = std::get<Arc>(next);
        return same(a->center_, b.center_) && same(a->start_, b.start_) && same(a->end_, b.end_) &&
               std::abs(Detail::Sweep(*a) - Detail::Sweep(b)) < std::numbers::pi;
    }
    if (const auto* a = std::get_if<ProjectedEllipse>(&kept)) {
        const auto& b = std::get<ProjectedEllipse>(next);
        return same(a->center_, b.center_) && std::abs(a->minor_ - b.minor_) <= tolerance &&
               (same(a->major_end_, b.major_end_) ||
                same(a->major_end_, b.center_ * 2. - b.major_end_));
    }
    if (const auto* a = std::get_if<ProjectedConic>(&kept)) {
        const auto& b = std::get<ProjectedConic>(next);
        return same(a->apex_, b.apex_) && std::abs(a->rho_ - b.rho_) <= 1.e-9 &&
               ((same(a->start_, b.start_) && same(a->end_, b.end_)) ||
                (same(a->start_, b.end_) && same(a->end_, b.start_)));
    }
    if (const auto* a = std::get_if<Spline>(&kept)) {
        const auto& b = std::get<Spline>(next);
        const auto& p = a->points_;
        return p.size() == b.points_.size() && a->control_ == b.control_ &&
               a->degree_ == b.degree_ && a->periodic_ == b.periodic_ && a->nurbs_ == b.nurbs_ &&
               (std::equal(p.begin(), p.end(), b.points_.begin(), same) ||
                (!a->nurbs_ && std::equal(p.begin(), p.end(), b.points_.rbegin(), same)));
    }
    return false;
}

}

/**
 * @brief Unites collinear intervals and removes repeated curved pieces.
 * @param pieces Input collection in priority order.
 * @param tolerance Linear tolerance in sketch units.
 * @return Merged lines followed by the retained nonline primitives.
 */
std::vector<Piece> DropCoincident(std::vector<Piece> pieces, double tolerance) {
    std::vector<PlanarLine> lines;
    std::size_t             kept = 0;
    for (auto& piece : pieces) {
        if (auto* line = std::get_if<PlanarLine>(&piece)) {
            lines.push_back(*line);
            continue;
        }

        /*
         * Compact the original buffer without moving a variant onto itself.
         * A retained point never makes a subsequent point redundant.
         */
        if (!std::holds_alternative<Point>(piece) &&
            std::any_of(pieces.begin(), pieces.begin() + kept, [&](const Piece& prior) {
                return Duplicate(prior, piece, tolerance);
            })) {
            continue;
        }
        if (&piece != &pieces[kept]) {
            pieces[kept] = std::move(piece);
        }
        ++kept;
    }
    pieces.resize(kept);
    if (lines.empty()) {
        return pieces;
    }

    std::vector<Piece> out;
    out.reserve(kept + lines.size());
    std::vector<unsigned char>             used(lines.size());
    std::vector<std::pair<double, double>> spans;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        if (used[i]) {
            continue;
        }
        const auto origin = lines[i][0];
        const auto unit   = UnitBetween(origin, lines[i][1]);
        if (!unit) {
            continue;
        }

        /*
         * Project both endpoints onto the first surviving support.
         * Its direction determines output order even for reversed spans.
         */
        spans.clear();
        for (std::size_t j = i; j < lines.size(); ++j) {
            if (used[j]) {
                continue;
            }
            const auto a = lines[j][0] - origin, b = lines[j][1] - origin;
            if (std::abs(Detail::Determinant(a, *unit)) <= tolerance &&
                std::abs(Detail::Determinant(b, *unit)) <= tolerance) {
                used[j]        = 1;
                const double s = glm::dot(a, *unit), t = glm::dot(b, *unit);
                spans.emplace_back(std::min(s, t), std::max(s, t));
            }
        }
        std::stable_sort(spans.begin(), spans.end(), [](const auto& a, const auto& b) {
            return std::strong_order(a.first, b.first) < 0;
        });
        for (std::size_t j = 0; j < spans.size();) {
            auto [start, end] = spans[j++];
            while (j < spans.size() && spans[j].first <= end + tolerance) {
                end = std::max(end, spans[j++].second);
            }
            out.emplace_back(PlanarLine{origin + *unit * start, origin + *unit * end});
        }
    }
    for (auto& piece : pieces) {
        out.push_back(std::move(piece));
    }
    return out;
}

}
