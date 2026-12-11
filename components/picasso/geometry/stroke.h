/**
 * @file stroke.h
 * @brief Expands path centerlines into contours for winding fill.
 */

#ifndef XOS_PICASSO_GEOMETRY_STROKE_H
#define XOS_PICASSO_GEOMETRY_STROKE_H

#include "path.h"
#include "stroke-style.h"

namespace XOS::Picasso {

/**
 * @brief Builds coverage geometry for a stroke with caps, joins, and dashes.
 * @param path Centerline in user units.
 * @param style Width, join, cap, dash cycle and phase.
 * @param tolerance Maximum curve control deviation in path units.
 * @return Positive-winding coverage contours. Components may overlap.
 * @throws std::invalid_argument If a dimension, dash cycle or tolerance is invalid.
 * @throws std::length_error If curve or dash subdivision exceeds its evaluation budget.
 */
[[nodiscard]] Path
StrokeOutline(const Path& path, const StrokeStyle& style, double tolerance = 0.1);

namespace Detail {

/**
 * @brief Builds a winding outline for the chosen raster sampling convention.
 * @param path Centerline in user coordinates.
 * @param style Width, join, cap and dash settings.
 * @param tolerance Maximum curve chord error.
 * @param mergeMiters Whether the analytic rasterizer may cancel interior strip edges.
 * @return Stroke geometry ready for winding fill.
 */
[[nodiscard]] Path
BuildStrokeOutline(const Path& path, const StrokeStyle& style, double tolerance, bool mergeMiters);

}

}

#endif
