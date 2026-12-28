/**
 * @file sheet-cut.cc
 * @brief Selects and publishes checked regions after a bounded sheet imprint.
 * @details Adapted from NVIDIA SMLib and SolidCore. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "held-kernel.h"
#include "planar-edit.h"
#include "sheet-imprint.h"
#include "solid/curve/plane-section.h"
#include "solid/runtime/work-scope.h"
#include "solid/split/sheet.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace {
using Parts = std::vector<PlanarSheet>;
using Point = glm::dvec3;

/**
 * @brief Finds the nearest material distance including inner rims and the plane offset.
 * @param section Validated planar face, in the same drawing frame as the source.
 * @param pick World point which may lie off the support plane.
 * @return Euclidean distance to the trimmed face.
 */
[[nodiscard]] double Distance(const Detail::Section& section, Point pick) {
    const auto&      frame = section.frame_;
    const auto       delta = pick - frame.origin_;
    const glm::dvec2 p{glm::dot(delta, frame.du_), glm::dot(delta, frame.dv_)};
    const double     height = glm::dot(delta, section.normal_);
    double           square = std::numeric_limits<double>::infinity();
    bool             inside = false;
    for (std::size_t i = 0; i < section.points_.size(); ++i) {
        const auto   a = section.points_[i], b = section.points_[section.next_[i]];
        const auto   v = b - a, w = p - a;
        const double t   = std::clamp(glm::dot(w, v) / glm::dot(v, v), 0., 1.);
        const auto   gap = w - t * v;
        square           = std::min(square, glm::dot(gap, gap));
        if ((a.y > p.y) != (b.y > p.y) && w.x < v.x * (w.y / v.y)) {
            inside = !inside;
        }
    }
    return inside ? std::abs(height) : std::sqrt(square + height * height);
}

/**
 * @brief Retains the nearest two distinct regions for one probe in constant space.
 */
struct Nearest {
    /**
     * @brief Winning face index and the two smallest Euclidean distances.
     */
    std::size_t id_    = 0;
    double      first_ = std::numeric_limits<double>::infinity(), second_ = first_;

    /**
     * @brief Compares one region once and keeps deterministic face order on ties.
     * @param face Region index.
     * @param distance Finite distance to the bounded face.
     */
    void Add(std::size_t face, double distance) noexcept {
        if (distance < first_) {
            second_ = first_;
            first_  = distance;
            id_     = face;
        } else {
            second_ = std::min(second_, distance);
        }
    }
};

/**
 * @brief Builds one checked sheet on its original surface domain with shared corner values.
 * @param body Source chart and support.
 * @param points Unmodified original or common intersection positions.
 * @param face One connected material region.
 * @return Fully built oriented sheet or no value for an invalid loop.
 */
[[nodiscard]] std::optional<PlanarSheet>
Publish(const PlanarSheet& body, std::span<const Point> points, const PlanarFace& face) {
    Detail::PlanarEdit edit(body);
    std::size_t        count = face.outer_.size();
    for (const auto& ring : face.holes_) {
        count += ring.size();
    }
    edit.edges_.reserve(count);
    edit.origins_.reserve(count);
    for (unsigned j = 0; j <= face.holes_.size(); ++j) {
        const auto& ring = j ? face.holes_[j - 1] : face.outer_;
        /*
         * PlanarSheet starts traversal with the last inserted edge. Insert the
         * common edge last so traversal begins on the new cut as in SmMerge.
         */
        for (std::size_t k = 1; k <= ring.size(); ++k) {
            const auto i = k == ring.size() ? 0 : k;
            const auto a = points[ring[i]], b = points[ring[i + 1 == ring.size() ? 0 : i + 1]];
            if (!edit.Line(a, b, {0, 0, j})) {
                return {};
            }
        }
    }
    return std::move(edit).Finish(1, nullptr);
}

/**
 * @brief Checks every region and the total area before materializing any selected result.
 * @param body Single target face.
 * @param sheet Finite cutter.
 * @param picks World probes or an empty list to return every separated piece.
 * @return Requested regions in imprint order, or no value for an unsafe result.
 */
[[nodiscard]] std::optional<Parts>
SelectRegions(const PlanarSheet& body, const PlanarSheet& sheet, std::span<const Point> picks) {
    for (const auto p : picks) {
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
            return {};
        }
    }
    const auto cut = Detail::ImprintSheet(body, sheet);
    if (!cut) {
        return {};
    }
    if (cut->faces_.empty() && picks.empty()) {
        return Parts{};
    }
    const auto count = cut->faces_.size();
    if (count < 2) {
        return {};
    }
    std::vector<Nearest> nearest(picks.size());
    double               area = 0.;
    for (std::size_t i = 0; i < count; ++i) {
        const auto region = Detail::ProjectFace(cut->points_, cut->faces_[i], body.Chart().frame_);
        Detail::Section section;
        if (WorkScope::Cancelled() ||
            Detail::PrepareSection(region, section) != BodyStatus::SUCCESS) {
            return {};
        }
        area += section.area_;
        for (std::size_t j = 0; j < picks.size(); ++j) {
            const auto d = Distance(section, picks[j]);
            if (!std::isfinite(d) || (j % 128 == 0 && WorkScope::Cancelled())) {
                return {};
            }
            nearest[j].Add(i, d);
        }
    }
    const auto original = body.Properties(0);
    if (!original || !(original->first > 0.) || !std::isfinite(area) ||
        std::abs(area - original->first) > 1.e-9 * original->first) {
        return {};
    }
    std::vector<unsigned char> selected(count, picks.empty());
    for (const auto& best : nearest) {
        if (best.second_ - best.first_ <= ZoneTolerance()) {
            return {};
        }
        selected[best.id_] = 1;
    }
    Parts result;
    result.reserve(picks.empty() ? count : std::min(count, picks.size()));
    for (std::size_t i = 0; i < count; ++i) {
        if (selected[i]) {
            auto part = Publish(body, cut->points_, cut->faces_[i]);
            if (!part || WorkScope::Cancelled()) {
                return {};
            }
            result.push_back(std::move(*part));
        }
    }
    return result;
}
}

/**
 * @brief Splits a polygonal face only where a bounded sheet separates its material.
 * @param body One planar face with straight edges and optional holes.
 * @param sheet Independent bounded polygonal cutter, also with optional holes.
 * @return Independent regions, an empty list for no split or no value on failure.
 */
std::optional<std::vector<PlanarSheet>> HeldKernel::SplitSheetWhereItCuts(
    const PlanarSheet& body,
    const PlanarSheet& sheet) {
    return SelectRegions(body, sheet, {});
}

/**
 * @brief Retains distinct regions nearest the supplied world points after a finite cut.
 * @param body Single polygonal target face.
 * @param sheet Bounded polygonal cutter.
 * @param points One to ten thousand region picks. Repeated picks keep one copy.
 * @return Separate trimmed sheets or no value for a miss, ambiguous pick or invalid input.
 */
std::optional<std::vector<PlanarSheet>> HeldKernel::TrimKeep(
    const PlanarSheet&          body,
    const PlanarSheet&          sheet,
    std::span<const glm::dvec3> points) {
    if (points.empty() || points.size() > 10000) {
        return {};
    }
    return SelectRegions(body, sheet, points);
}

/**
 * @brief Trims two polygonal faces against their original bounds in one transaction.
 * @param a First face.
 * @param b Second face.
 * @param keepA World point selecting a region of the first face.
 * @param keepB World point selecting a region of the second face.
 * @return Both retained regions, or no value if either cut fails. No implicit extension.
 */
std::optional<std::pair<PlanarSheet, PlanarSheet>> HeldKernel::MutualTrim(
    const PlanarSheet& a,
    const PlanarSheet& b,
    const glm::dvec3&  keepA,
    const glm::dvec3&  keepB) {
    auto first = TrimKeep(a, b, {&keepA, 1});
    if (!first || first->size() != 1) {
        return {};
    }
    auto second = TrimKeep(b, a, {&keepB, 1});
    if (!second || second->size() != 1 || WorkScope::Cancelled()) {
        return {};
    }
    return std::pair{std::move(first->front()), std::move(second->front())};
}

}
