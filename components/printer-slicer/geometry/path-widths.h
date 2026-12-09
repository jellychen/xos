/**
 * @file
 * @brief Defines the shared extrusion width contract for planned and exported paths.
 */

#ifndef PRINTER_SLICER_GEOMETRY_PATH_WIDTHS_H
#define PRINTER_SLICER_GEOMETRY_PATH_WIDTHS_H

#include "../toolpath.h"

#include <algorithm>

namespace XOS::PrinterSlicer::Detail {

/**
 * @brief Checks bead dimensions and optional per-segment width metadata.
 * @param path Planned path with at least two distinct point slots.
 * @param height Layer thickness in millimeters.
 * @return True when all widths are finite, printable, and consistent with the declared envelope.
 */
inline bool HasValidWidths(const Toolpath& path, double height) noexcept {
    if (!(path.width_ >= height - 1e-10 && path.width_ <= 10.0)) {
        return false;
    }
    return path.segment_widths_.empty() ||
           (path.segment_widths_.size() == path.SegmentCount() &&
            std::all_of(
                path.segment_widths_.begin(), path.segment_widths_.end(), [&](double width) {
                    return width >= height - 1e-10 && width <= path.width_;
                }));
}

/**
 * @brief Determines the envelope contributed by the segments incident to a point.
 * @param path Path with a validated width field and at least one segment.
 * @param point Index into the path point array.
 * @return Largest incident width in millimeters.
 */
inline double WidthAtPoint(const Toolpath& path, std::size_t point) noexcept {
    if (path.segment_widths_.empty()) {
        return path.width_;
    }

    const auto last     = path.SegmentCount() - 1;
    const auto previous = point == 0 ? (path.closed_ ? last : 0) : point - 1;
    return std::max(path.SegmentWidth(previous), path.SegmentWidth(std::min(point, last)));
}

}

#endif
