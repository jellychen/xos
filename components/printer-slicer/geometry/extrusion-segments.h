/**
 * @file
 * @brief Shares the deposited stroke geometry used in export, inspection, and material estimates.
 */

#ifndef PRINTER_SLICER_GEOMETRY_EXTRUSION_SEGMENTS_H
#define PRINTER_SLICER_GEOMETRY_EXTRUSION_SEGMENTS_H

#include "../toolpath.h"

#include <numbers>

#include <glm/geometric.hpp>

namespace XOS::PrinterSlicer::Detail {

/**
 * @brief Decimal places in machine XYZ commands and the corresponding grid spacing in mm.
 */
inline constexpr int    kPositionDecimals = 5;
inline constexpr double kPositionStep     = [] {
    double units = 1.0;
    for (int i = 0; i < kPositionDecimals; ++i) {
        units *= 10.0;
    }
    return 1.0 / units;
}();

/**
 * @brief Fold moves shorter than one grid step into the next depositing move.
 */
inline constexpr double kMinExtrusionMove = kPositionStep;

/**
 * @brief Checks if binary32 mesh storage rounded a layer boundary up by at most half a Z unit.
 * @param top Exact model top in millimeters.
 * @param target Nominal deposition boundary.
 * @return True only for the binary32 representation of this specific boundary.
 */
inline bool IsRoundedLayerTop(double top, double target) noexcept {
    return top > target && top - target <= kPositionStep * 0.5 &&
           top == static_cast<double>(static_cast<float>(target));
}

/**
 * @brief Computes the area of a flattened bead with semicircular sides.
 * @param height Deposition layer thickness in millimeters.
 * @param width Deposited width in millimeters.
 * @return Cross-sectional area in square millimeters.
 */
inline double BeadArea(double height, double width) noexcept {
    return height * (width - height * (1.0 - std::numbers::pi / 4.0));
}

/**
 * @brief Determines the input filament cross-section for converting volume to consumed length.
 * @param diameter Filament diameter in millimeters.
 * @return Cross-sectional area in square millimeters.
 */
inline double FilamentArea(double diameter) noexcept {
    return std::numbers::pi * diameter * diameter * 0.25;
}

/**
 * @brief Visits the bead segments that produce depositing movement, in emission order.
 * @param path Validated path with at least two points and matching width metadata.
 * @param reverse Traverse from the last point. Closed paths also return to this point.
 * @param visit Callback receiving start, end, distance, and width in millimeters.
 * @return True after visiting all moves. A false callback result stops iteration.
 */
template <typename Visitor>
bool VisitExtrusionSegments(const Toolpath& path, bool reverse, const Visitor& visit) {
    const auto count = path.points_.size();
    auto       start = reverse ? path.points_.back() : path.points_.front();
    for (std::size_t step = 0; step < path.SegmentCount(); ++step) {
        const auto   segment  = reverse ? (step + 1 == count ? count - 1 : count - 2 - step) : step;
        const auto   end      = path.points_[reverse ? segment : (segment + 1) % count];
        const double distance = glm::length(end - start);
        if (distance >= kMinExtrusionMove) {
            if (!visit(start, end, distance, path.SegmentWidth(segment))) {
                return false;
            }
            start = end;
        }
    }
    return true;
}

}

#endif
