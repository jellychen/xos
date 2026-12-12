/**
 * @file
 * @brief Implements exact segment clearance tests for regional support routing.
 */

#include "support-footprint.h"

#include "../../geometry/extrusion-segments.h"
#include "../../geometry/segment-distance.h"
#include "../../geometry/scan-line.h"

#include <algorithm>

namespace XOS::PrinterSlicer::Detail {

/**
 * @brief Checks capsule clearance by boundary distance and solid parity.
 * @param model Current model section.
 * @param footprint Tested capsule in local XY.
 * @param gap Additional separation from the model in millimeters.
 * @param inside Whether to require a fully supported landing.
 * @return True if the expanded capsule satisfies the requested placement.
 */
bool FitsSupportSection(
    const EdgeIndex&        model,
    const SupportFootprint& footprint,
    double                  gap,
    bool                    inside) {
    if (Contains(model, footprint.a_) != inside) {
        return false;
    }
    const double radius = footprint.radius_ + gap;
    const auto   low    = glm::min(footprint.a_, footprint.b_) - radius;
    const auto   high   = glm::max(footprint.a_, footprint.b_) + radius;
    bool         clear  = true;
    VisitEdges(
        model,
        [&](const Bounds& box) {
            return clear && glm::all(glm::lessThanEqual(low, box[1])) &&
                   glm::all(glm::lessThanEqual(box[0], high));
        },
        [&](const Edge& edge) {
            clear &= SegmentDistanceSquared(footprint.a_, footprint.b_, edge.a_, edge.b_) >=
                     radius * radius;
        });
    return clear;
}

/**
 * @brief Unions the portions of a base stroke actually covered by underlying model paths.
 * @param layer Model layer under the proposed base.
 * @param a Start of the base center stroke in input XY.
 * @param b End of the base center stroke in input XY.
 * @return True for complete deposited coverage.
 */
bool HasDepositedFooting(const Layer& layer, glm::dvec2 a, glm::dvec2 b) {
    const double length = glm::length(b - a);
    if (!(length > 0.0)) {
        return false;
    }
    const auto direction = (b - a) / length;
    const auto low = glm::min(a, b), high = glm::max(a, b);
    Intervals  covered;
    for (const auto& path : layer.paths_) {
        if (IsSupport(path.role_) || path.role_ == PathRole::IRONING) {
            continue;
        }
        VisitExtrusionSegments(path, false, [&](glm::dvec2 p, glm::dvec2 q, double, double width) {
            const double radius = 0.5 * width;
            if (glm::all(glm::lessThanEqual(glm::min(p, q) - radius, high)) &&
                glm::all(glm::lessThanEqual(low, glm::max(p, q) + radius))) {
                AppendCapsuleIntervals(p - a, q - a, direction, {0.0, length}, radius, covered);
            }
            return true;
        });
    }
    std::ranges::sort(covered, {}, [](glm::dvec2 interval) { return interval.x; });
    double end = 0.0;
    for (const auto interval : covered) {
        if (interval.x > end + 1e-8) {
            break;
        }
        end = std::max(end, interval.y);
    }
    return end >= length - 1e-8;
}

/**
 * @brief Creates one sparse interval index per layer.
 * @param layers Number of deposition layers.
 */
SupportOccupancy::SupportOccupancy(std::size_t layers) : rows_(layers), heights_(layers) {
}

/**
 * @brief Visits previously reserved capsules whose Y and X extents may intersect.
 * @param layer Index of the current layer.
 * @param footprint Candidate support envelope.
 * @return True when two outer envelopes intersect in positive area.
 */
bool SupportOccupancy::Overlaps(std::size_t layer, const SupportFootprint& footprint) const {
    const auto  low  = glm::min(footprint.a_, footprint.b_) - footprint.radius_;
    const auto  high = glm::max(footprint.a_, footprint.b_) + footprint.radius_;
    const auto& row  = rows_[layer];
    for (auto it = row.lower_bound(low.y - heights_[layer]); it != row.end() && it->first < high.y;
         ++it) {
        const auto& other = it->second;
        if (std::max(other.a_.y, other.b_.y) + other.radius_ <= low.y ||
            std::max(other.a_.x, other.b_.x) + other.radius_ <= low.x ||
            std::min(other.a_.x, other.b_.x) - other.radius_ >= high.x) {
            continue;
        }
        const double distance = footprint.radius_ + other.radius_;
        if (SegmentDistanceSquared(footprint.a_, footprint.b_, other.a_, other.b_) <
            distance * distance) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Inserts an accepted outer envelope into the Y interval index.
 * @param layer Deposition layer.
 * @param footprint Envelope in local XY.
 */
void SupportOccupancy::Add(std::size_t layer, const SupportFootprint& footprint) {
    const double low  = std::min(footprint.a_.y, footprint.b_.y) - footprint.radius_;
    const double high = std::max(footprint.a_.y, footprint.b_.y) + footprint.radius_;
    pending_.emplace_back(layer, rows_[layer].emplace(low, footprint));
    heights_[layer] = std::max(heights_[layer], high - low);
}

/**
 * @brief Releases trial handles while preserving all accepted reservations.
 */
void SupportOccupancy::Commit() noexcept {
    pending_.clear();
}

/**
 * @brief Restores layer paths and exact occupancy to the preceding region boundary.
 * @param layers Layer paths appended in reservation order.
 */
void SupportOccupancy::Rollback(std::span<Layer> layers) {
    for (auto it = pending_.rbegin(); it != pending_.rend(); ++it) {
        rows_[it->first].erase(it->second);
        layers[it->first].paths_.pop_back();
    }
    // A larger cached search interval remains conservative after removing a long stroke.
    pending_.clear();
}

}
