/**
 * @file region.cc
 * @brief Constructs canonical planar boolean regions from directed boundary intervals.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "boolean.h"
#include "material.h"
#include "overlay.h"
#include "solid/construct/section.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace {
using Point = glm::dvec2;
using Ring  = std::vector<Point>;

/**
 * @brief Adds the boundary of one validated region in shared planar coordinates.
 * @param source Input normalized loops.
 * @param reference Shared support and orientation.
 * @param mask Operand bit.
 * @param epsilon Plane agreement tolerance.
 * @param overlay Candidate arrangement.
 * @return False if a ring leaves the plane or loses an edge at this resolution.
 */
[[nodiscard]] bool InsertRegion(
    const Detail::Section& source,
    const Detail::Section& reference,
    unsigned               mask,
    double                 epsilon,
    Detail::Overlay&       overlay) {
    const auto&           frame   = source.frame_;
    const auto&           base    = reference.frame_;
    const auto            delta   = frame.origin_ - base.origin_;
    const bool            reverse = glm::dot(source.normal_, reference.normal_) < 0.;
    std::vector<unsigned> nodes;
    nodes.reserve(source.points_.size());
    for (const auto uv : source.points_) {
        const auto offset = delta + uv.x * frame.du_ + uv.y * frame.dv_;
        if (!(std::abs(glm::dot(offset, reference.normal_)) <= epsilon)) {
            return false;
        }
        const auto local = &source == &reference
                               ? uv
                               : Point{glm::dot(offset, base.du_), glm::dot(offset, base.dv_)};
        nodes.push_back(overlay.Node(local));
    }
    for (unsigned i = 0; i < nodes.size(); ++i) {
        const auto a = nodes[i], b = nodes[source.next_[i]];
        if (a == b) {
            return false;
        }
        overlay.Add(reverse ? b : a, reverse ? a : b, mask);
    }
    return true;
}

/**
 * @brief Orders components by the first corner of their canonical outer boundary.
 * @param a First corner.
 * @param b Second corner.
 * @return True for lexicographically increasing coordinates.
 */
[[nodiscard]] bool Earlier(Point a, Point b) noexcept {
    return a.x == b.x ? a.y < b.y : a.x < b.x;
}

/**
 * @brief Removes intermediate points on a straight run and fixes the cyclic start.
 * @param ring Candidate exterior or hole.
 * @param epsilon Linear precision at model scale.
 */
void Canonicalize(Ring& ring, double epsilon) {
    /*
     * Remove strictly intermediate vertices without erasing a reversal or a short corner.
     */
    std::size_t count    = 0;
    const auto  first    = ring.front();
    auto        previous = ring.back();
    for (std::size_t i = 0; i < ring.size(); ++i) {
        const auto point = ring[i], next = i + 1 == ring.size() ? first : ring[i + 1];
        const auto a = point - previous, b = next - point;
        if (glm::dot(a, b) <= 0. ||
            std::abs(a.x * b.y - a.y * b.x) > epsilon * glm::length(a + b)) {
            ring[count++] = point;
            previous      = point;
        }
    }
    ring.resize(count);
    std::rotate(ring.begin(), std::min_element(ring.begin(), ring.end(), Earlier), ring.end());
}

/**
 * @brief Restores canonical loops and sorts holes and components by their first corners.
 * @param overlay Borrowed planar arrangement.
 * @param faces Traced planar loops.
 * @param frame Shared sketch frame.
 * @param epsilon Model-space resolution.
 * @param validate Check each triangulation unless a following extrusion does so.
 * @return Owned planar components, or no value for an invalid boundary.
 */
std::optional<std::vector<Region>> ReadRegions(
    const Detail::Overlay&      overlay,
    std::span<const PlanarFace> faces,
    const PlaneForm&            frame,
    double                      epsilon,
    bool                        validate) {
    std::vector<Region> result;
    result.reserve(faces.size());
    const auto order = [](const Ring& x, const Ring& y) { return Earlier(x.front(), y.front()); };
    for (const auto& face : faces) {
        auto& region  = result.emplace_back();
        region.frame_ = frame;
        for (std::size_t i = 0; i <= face.holes_.size(); ++i) {
            const auto& source = i ? face.holes_[i - 1] : face.outer_;
            auto&       ring   = i ? region.holes_.emplace_back() : region.outer_;
            ring.reserve(source.size());
            for (auto id : source) {
                ring.push_back(overlay.Position(id));
            }
            Canonicalize(ring, epsilon);
            if (ring.size() < 3) {
                return std::nullopt;
            }
        }
        std::sort(region.holes_.begin(), region.holes_.end(), order);
        Detail::Section check;
        if (validate && Detail::PrepareSection(region, check) != BodyStatus::SUCCESS) {
            return std::nullopt;
        }
    }
    std::ranges::sort(result, order, &Region::outer_);
    return result;
}

/**
 * @brief Overlays every source ring before rejecting contacts in the final material.
 * @param regions Coplanar sketches.
 * @param validate Triangulate the output during reconstruction.
 * @return Normalized disjoint material, or no value on failure.
 */
std::optional<std::vector<Region>> Unite(std::span<const Region> regions, bool validate) {
    if (regions.empty() || regions.size() > Detail::Overlay::kSpanLimit / 3) {
        return std::nullopt;
    }

    /*
     * Normalize each sketch separately so overlapping holes, reversed frames
     * and repeated outlines all contribute with the correct winding.
     */
    std::vector<Detail::Section> sections;
    sections.reserve(regions.size());
    double      epsilon = 0.;
    std::size_t count   = 0;
    for (const auto& region : regions) {
        auto& section = sections.emplace_back();
        if (Detail::PrepareLoops(region.outer_, region.holes_, region.frame_, section) !=
            BodyStatus::SUCCESS) {
            return std::nullopt;
        }
        count += section.points_.size();
        if (count > Detail::Overlay::kSpanLimit) {
            return std::nullopt;
        }
        epsilon = std::max(epsilon, 4. * section.epsilon_);
    }
    Detail::Overlay overlay;
    overlay.Reset(epsilon);
    std::vector<PlanarFace> faces;
    if (count >= 16) {
        const auto swept = overlay.UniteOrthogonal(sections, epsilon, faces);
        if (swept.has_value()) {
            if (!*swept) {
                return std::nullopt;
            }
            return ReadRegions(overlay, faces, sections.front().frame_, epsilon, validate);
        }
    }
    for (const auto& section : sections) {
        if (!InsertRegion(section, sections.front(), 1, epsilon, overlay)) {
            return std::nullopt;
        }
    }
    if (!overlay.Unite(faces)) {
        return std::nullopt;
    }
    return ReadRegions(overlay, faces, sections.front().frame_, epsilon, validate);
}

}

/**
 * @brief Unites coplanar polygonal material before evaluating contacts between islands.
 * @param regions Nonempty set of sketches, each in its own coplanar frame.
 * @return Disjoint components in the first frame, or no value for an unsafe boundary.
 */
std::optional<std::vector<Region>> RegionUnion(std::span<const Region> regions) {
    return Unite(regions, true);
}

/**
 * @brief Extrudes the union of all coplanar sketches between two signed levels.
 * @param regions Nonempty polygonal regions with optional holes.
 * @param start Lower level along the first sketch normal.
 * @param end Upper level, strictly above start.
 * @return All connected solids in canonical order, or no value if any component fails.
 */
std::optional<std::vector<Body>>
ExtrudeMaterial(std::span<const Region> regions, double start, double end) {
    const auto height = end - start;
    if (!(height > 0. && std::isfinite(height))) {
        return std::nullopt;
    }
    auto material = Unite(regions, false);
    if (!material) {
        return std::nullopt;
    }

    /*
     * Use the first normal for all components, including sketches drawn in
     * reversed frames. Publish only after every region produces a closed shell.
     */
    std::vector<Body> result;
    result.reserve(material->size());
    for (auto& region : *material) {
        auto& frame = region.frame_;
        frame.origin_ += start * glm::cross(frame.du_, frame.dv_);
        if (!result.emplace_back(Extrude(region, height))) {
            return std::nullopt;
        }
    }
    return result;
}

/**
 * @brief Overlays two validated regions in the first operand's sketch coordinates.
 * @param a First region.
 * @param b Coplanar second region in either frame orientation.
 * @param op Material rule.
 * @return Canonically ordered regions, including a valid empty result, or no value on failure.
 */
std::optional<std::vector<Region>> RegionBoolean(const Region& a, const Region& b, BoolOp op) {
    Detail::Section left, right;
    if (!Detail::ValidOperation(op) ||
        Detail::PrepareLoops(a.outer_, a.holes_, a.frame_, left) != BodyStatus::SUCCESS ||
        Detail::PrepareLoops(b.outer_, b.holes_, b.frame_, right) != BodyStatus::SUCCESS) {
        return std::nullopt;
    }

    /*
     * Keep tolerances in model units. Never combine separated parallel sketches.
     */
    const double    epsilon = std::max(left.epsilon_, right.epsilon_) * 4.;
    Detail::Overlay overlay;
    overlay.Reset(epsilon);
    std::vector<PlanarFace> faces;
    if (!InsertRegion(left, left, 1, epsilon, overlay) ||
        !InsertRegion(right, left, 4, epsilon, overlay) || !overlay.Resolve(op, faces)) {
        return std::nullopt;
    }
    return ReadRegions(overlay, faces, left.frame_, epsilon, true);
}

}
