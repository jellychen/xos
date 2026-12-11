/**
 * @file stroke-style.h
 * @brief Geometry parameters for outlining a stroked path.
 */

#ifndef XOS_PICASSO_GEOMETRY_STROKE_STYLE_H
#define XOS_PICASSO_GEOMETRY_STROKE_STYLE_H

#include <span>

namespace XOS::Picasso {

/**
 * @brief Selects endpoints for open contours and visible dash runs.
 */
enum class LineCap {
    /**
     * @brief End at the centerline endpoint.
     */
    BUTT,

    /**
     * @brief Add a semicircle of radius half the stroke width.
     */
    ROUND,

    /**
     * @brief Extend the outline by half the stroke width.
     */
    SQUARE,
};

/**
 * @brief Selects the outside corner of a stroke.
 */
enum class LineJoin {
    /**
     * @brief Intersect the offset edges up to the miter limit.
     */
    MITER,

    /**
     * @brief Connect offset edges with a circular sector.
     */
    ROUND,

    /**
     * @brief Connect offset edges with a straight edge.
     */
    BEVEL,
};

/**
 * @brief Defines stroke geometry in the same units as the input path.
 */
struct StrokeStyle {
    /**
     * @brief Stroke width in user units.
     */
    double width_ = 2.0;

    /**
     * @brief Maximum permitted ratio of miter length to stroke half-width.
     */
    double miter_limit_ = 10.0;

    /**
     * @brief End shape of an open stroke or an individual dash.
     */
    LineCap cap_ = LineCap::BUTT;

    /**
     * @brief Shape used where successive stroke segments meet.
     */
    LineJoin join_ = LineJoin::MITER;

    /**
     * @brief Borrowed alternating on/off lengths in user units. Odd cycles repeat twice.
     */
    std::span<const double> dashes_{};

    /**
     * @brief Signed offset into the repeating dash cycle, in user units.
     */
    double dash_offset_ = 0.0;
};

}

#endif
