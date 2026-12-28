/**
 * @file inspection-site.h
 * @brief Retain small, world-space selections from a completed geometry audit.
 */
#ifndef APP_SR3D_MODEL_INSPECTION_SITE_H
#define APP_SR3D_MODEL_INSPECTION_SITE_H

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace XOS::Sr3d::Detail {

/**
 * @brief One vertex, edge, opening, polygon or pair of intersecting polygons.
 */
struct InspectionSite {
    using Point = std::array<float, 3>;

    /**
     * @brief Inline coordinates, first polygon end and total number of source points.
     */
    std::array<Point, 8> points_{};
    std::uint16_t        first_ = 0;
    std::uint16_t        count_ = 0;

    /**
     * @brief Only a long boundary loop shares external storage across focus events.
     */
    std::shared_ptr<const std::vector<Point>> boundary_;

    /**
     * @brief Ordered source vertices only for proven simple cycles, never sampled edges.
     */
    std::shared_ptr<const std::vector<std::uint32_t>> rim_;

    /**
     * @brief Largest chord of the opening in world millimeters, measured once on the worker.
     */
    double diameter_ = 0.;

    /**
     * @brief Borrow the complete positions while this marker is retained.
     * @return The ordered boundary, or the inline source vertices for a short guide.
     */
    [[nodiscard]] std::span<const Point> Points() const noexcept {
        if (boundary_) {
            return *boundary_;
        }
        return {points_.data(), std::min<std::size_t>(count_, points_.size())};
    }

    /**
     * @brief Bound the retained source elements in the same space as the camera.
     * @return Lower and upper world corners.
     */
    [[nodiscard]] std::array<Point, 2> Bounds() const noexcept {
        const auto points = Points();
        if (points.empty()) {
            return {};
        }
        Point low = points.front(), high = low;
        for (const auto& point : points.subspan(1)) {
            for (unsigned axis = 0; axis < 3; ++axis) {
                low[axis]  = std::min(low[axis], point[axis]);
                high[axis] = std::max(high[axis], point[axis]);
            }
        }
        return {low, high};
    }
};

/**
 * @brief Match the topology, open boundary and contact rows, in that order.
 */
using InspectionSites = std::array<std::vector<InspectionSite>, 3>;

}
#endif
