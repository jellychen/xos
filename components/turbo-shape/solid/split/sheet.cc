/**
 * @file sheet.cc
 * @brief Trims an open polygonal sheet without closing or thickening it.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "sheet.h"
#include "plane-cut.h"
#include "split.h"

#include <cmath>
#include <limits>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Projects an oriented face into a supplied orthonormal drawing frame.
 * @param points Shared position table.
 * @param face Oriented rings on the drawing plane.
 * @param frame Coordinates retained by the caller.
 * @return Independent planar loops ready for profile validation.
 */
Region Detail::ProjectFace(
    std::span<const glm::dvec3> points,
    const PlanarFace&           face,
    const PlaneForm&            frame) {
    Region region;
    region.frame_ = frame;
    for (std::size_t i = 0; i <= face.holes_.size(); ++i) {
        const auto& ring   = i ? face.holes_[i - 1] : face.outer_;
        auto&       target = i ? region.holes_.emplace_back() : region.outer_;
        target.reserve(ring.size());
        for (auto v : ring) {
            const auto delta = points[v] - frame.origin_;
            target.emplace_back(glm::dot(delta, frame.du_), glm::dot(delta, frame.dv_));
        }
    }
    return region;
}

/**
 * @brief Cuts an open sheet and retains the pieces on the side of a reference point.
 * @param sheet Bounded input polygon with optional inner rings.
 * @param tool Infinite plane.
 * @param keep World point selecting the retained half-space.
 * @return All retained components after validating both sides and their combined area.
 */
std::optional<std::vector<Region>>
TrimKeep(const Region& sheet, const PlaneForm& tool, const glm::dvec3& keep) {
    Detail::Section source;
    if (Detail::PrepareLoops(sheet.outer_, sheet.holes_, sheet.frame_, source) !=
        BodyStatus::SUCCESS) {
        return std::nullopt;
    }

    /*
     * Each open edge has a single use. The section successor table closes
     * each ring separately and already accounts for reversed user input.
     */
    Boundary    boundary;
    const auto& plane = source.frame_;
    const auto  count = source.points_.size();
    boundary.vertices_.reserve(count);
    boundary.edges_.reserve(count);
    boundary.uses_.reserve(count);
    constexpr auto kOpen = std::numeric_limits<std::uint32_t>::max();
    boundary.faces_.push_back({plane, 0, unsigned(source.offsets_.size() - 1)});
    for (unsigned i = 0; i + 1 < source.offsets_.size(); ++i) {
        const auto first = source.offsets_[i], end = source.offsets_[i + 1];
        boundary.loops_.push_back({0, first, end - first});
        for (auto v = first; v < end; ++v) {
            const auto uv = source.points_[v];
            boundary.vertices_.push_back(plane.origin_ + uv.x * plane.du_ + uv.y * plane.dv_);
            boundary.edges_.emplace_back(v, kOpen);
            boundary.uses_.push_back({v, v, i, source.next_[v], kOpen, uv});
        }
    }
    Detail::PlaneCut cut;
    if (!cut.Prepare(boundary, tool)) {
        return std::nullopt;
    }
    const auto offset   = keep - tool.origin_;
    const auto distance = glm::dot(offset, cut.normal_);
    if (!(std::isfinite(distance) &&
          std::abs(distance) >
              32. * std::numeric_limits<double>::epsilon() * glm::length(offset))) {
        return std::nullopt;
    }

    /*
     * The selected side can be disconnected. Validate all loops and preserve
     * the original plane for downstream sketch operations.
     */
    Detail::Contours        contours(cut.points_);
    std::vector<PlanarFace> back, front;
    if (!cut.Clip(boundary, boundary.uses_, plane, contours, back, front)) {
        return std::nullopt;
    }
    double              area = 0.;
    std::vector<Region> retained;
    for (const auto* side : {&back, &front}) {
        for (const auto& face : *side) {
            auto            piece = Detail::ProjectFace(cut.points_, face, plane);
            Detail::Section check;
            if (Detail::PrepareSection(piece, check) != BodyStatus::SUCCESS) {
                return std::nullopt;
            }
            area += check.area_;
            if ((side == &front) == (distance > 0.)) {
                retained.push_back(std::move(piece));
            }
        }
    }
    if (retained.empty() || std::abs(area - source.area_) > 1.e-10 * source.area_) {
        return std::nullopt;
    }
    return retained;
}

}
