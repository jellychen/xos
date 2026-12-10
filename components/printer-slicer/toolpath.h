/**
 * @file
 * @brief Defines the printable motions produced by the geometry pipeline.
 */

#ifndef PRINTER_SLICER_TOOLPATH_H
#define PRINTER_SLICER_TOOLPATH_H

#include "support-mode.h"

#include <cstddef>
#include <vector>

#include <glm/vec2.hpp>

namespace XOS::PrinterSlicer {

/**
 * @brief Classifies an extrusion for downstream motion planning.
 */
enum class PathRole {
    /**
     * @brief The wall nearest an exterior or hole boundary.
     */
    OUTER_WALL,
    /**
     * @brief An additional inset wall.
     */
    INNER_WALL,
    /**
     * @brief Dense fill at exposed surfaces or under a solid-fill setting.
     */
    SOLID_FILL,
    /**
     * @brief The selected rows inside a covered layer region.
     */
    SPARSE_FILL,
    /**
     * @brief An extrusion crossing a gap while anchored by the preceding model layer.
     */
    BRIDGE,
    /**
     * @brief A reduced-width extrusion along a narrow feature.
     */
    THIN_WALL,
    /**
     * @brief Load-bearing support extrusion beneath the model.
     */
    SUPPORT,
    /**
     * @brief Support extrusion at the interface with a supported feature.
     */
    SUPPORT_INTERFACE,
    /**
     * @brief Monotonic fill at an exposed top surface.
     */
    TOP_SURFACE,
    /**
     * @brief Low-flow finishing strokes over previously deposited top skin.
     */
    IRONING,
};

/**
 * @brief Classifies both structural and contact-interface support extrusion.
 * @param role Toolpath feature role.
 * @return True for material included in support consumption.
 */
[[nodiscard]] constexpr bool IsSupport(PathRole role) noexcept {
    return role == PathRole::SUPPORT || role == PathRole::SUPPORT_INTERFACE;
}

/**
 * @brief Stores contiguous extrusion with optional segment widths and no travel motion.
 */
struct Toolpath {
    /**
     * @brief XY extrusion points in millimeters.
     */
    std::vector<glm::dvec2> points_;
    /**
     * @brief Feature role for speed and flow policies.
     */
    PathRole role_ = PathRole::OUTER_WALL;
    /**
     * @brief Nominal width in millimeters, or the maximum for a variable-width path.
     */
    double width_ = 0.0;
    /**
     * @brief Whether to extrude from the last point back to the first.
     */
    bool closed_ = false;
    /**
     * @brief Optional deposited width of each segment in millimeters.
     * @details When set, contains SegmentCount() entries in traversal order.
     */
    std::vector<double> segment_widths_{};
    /**
     * @brief Selected support structure for preview and inspection.
     */
    SupportForm support_form_ = SupportForm::NONE;

    /**
     * @brief Counts consecutive segments and the closing segment of a closed path.
     * @return Segment count, or zero if the path has no points.
     */
    [[nodiscard]] std::size_t SegmentCount() const noexcept {
        return points_.empty() ? 0 : points_.size() - (closed_ ? 0 : 1);
    }

    /**
     * @brief Returns the deposited width of a segment in millimeters.
     * @param segment Index less than SegmentCount().
     * @return Local width, or the nominal width for a uniform path.
     */
    [[nodiscard]] double SegmentWidth(std::size_t segment) const noexcept {
        return segment_widths_.empty() ? width_ : segment_widths_[segment];
    }
};

}

#endif
