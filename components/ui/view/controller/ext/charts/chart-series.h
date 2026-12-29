/**
 * @file chart-series.h
 * @brief Typed two-dimensional chart input.
 */

#ifndef NXR_UI_CHART_SERIES_H
#define NXR_UI_CHART_SERIES_H

#include "chart-point.h"

#include "include/core/SkColor.h"

#include <initializer_list>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace XOS::UI {

/**
 * @brief Rendering strategy of a chart series.
 */
enum class ChartType {
    /**
     * @brief Connected samples.
     */
    LINE,

    /**
     * @brief Connected samples filled to the zero baseline.
     */
    AREA,

    /**
     * @brief Vertical bars, optionally stacked with other bar series.
     */
    BAR,

    /**
     * @brief Independent marks in Cartesian coordinates.
     */
    SCATTER,

    /**
     * @brief Positive values as sectors of a circle.
     */
    PIE,

    /**
     * @brief Positive values as sectors of a ring.
     */
    DONUT,

    /**
     * @brief Indexed dimensions on a shared radial scale.
     */
    RADAR,

    /**
     * @brief Single reading within a configurable interval.
     */
    GAUGE,

    /**
     * @brief Layered hierarchy.
     */
    TREE,

    /**
     * @brief Nested rectangles sized by leaf weight.
     */
    TREEMAP,

    /**
     * @brief Circular layout of connected nodes.
     */
    GRAPH,

    /**
     * @brief Circular ribbons showing relationship weights.
     */
    CHORD,

    /**
     * @brief Weighted directed flow across layers.
     */
    SANKEY,
};

/**
 * @brief One named dataset with optional color override.
 */
struct ChartSeries {
    /**
     * @brief Create a line series with x coordinates generated from the item indices.
     * @param values Borrowed values. NaN leaves a gap.
     * @param name Optional legend label.
     * @return Owned series suitable for SetData.
     */
    [[nodiscard]] static ChartSeries Line(
        std::span<const double> values,
        std::string_view        name = {});

    /**
     * @brief Create a line series from a braced list of values.
     * @param values Borrowed list of y coordinates.
     * @param name Optional legend label.
     * @return Owned series suitable for SetData.
     */
    [[nodiscard]] static ChartSeries Line(
        std::initializer_list<double> values,
        std::string_view              name = {}) {
        return Line(std::span(values.begin(), values.size()), name);
    }

    /**
     * @brief Create a area series with x coordinates generated from the item indices.
     * @param values Borrowed values. NaN leaves a gap.
     * @param name Optional legend label.
     * @return Owned series suitable for SetData.
     */
    [[nodiscard]] static ChartSeries Area(
        std::span<const double> values,
        std::string_view        name = {});

    /**
     * @brief Create a area series from a braced list of values.
     * @param values Borrowed list of y coordinates.
     * @param name Optional legend label.
     * @return Owned series suitable for SetData.
     */
    [[nodiscard]] static ChartSeries Area(
        std::initializer_list<double> values,
        std::string_view              name = {}) {
        return Area(std::span(values.begin(), values.size()), name);
    }

    /**
     * @brief Create a bar series with x coordinates generated from the item indices.
     * @param values Borrowed values. NaN leaves a gap.
     * @param name Optional legend label.
     * @return Owned series suitable for SetData.
     */
    [[nodiscard]] static ChartSeries Bars(
        std::span<const double> values,
        std::string_view        name = {});

    /**
     * @brief Create a bar series from a braced list of values.
     * @param values Borrowed list of y coordinates.
     * @param name Optional legend label.
     * @return Owned series suitable for SetData.
     */
    [[nodiscard]] static ChartSeries Bars(
        std::initializer_list<double> values,
        std::string_view              name = {}) {
        return Bars(std::span(values.begin(), values.size()), name);
    }

    /**
     * @brief Create a scatter series without copying a moved point vector.
     * @param points Owned points in source order.
     * @param name Optional legend label.
     * @return Owned series suitable for SetData.
     */
    [[nodiscard]] static ChartSeries Scatter(
        std::vector<ChartPoint> points,
        std::string_view        name = {});

    /**
     * @brief Make one radar profile in the order of the dimensions.
     * @param values Borrowed dimension values.
     * @param name Optional legend label.
     * @return Owned profile.
     */
    [[nodiscard]] static ChartSeries Radar(
        std::span<const double> values,
        std::string_view        name = {});

    /**
     * @brief Make a radar profile from braced values.
     * @param values Borrowed dimension values.
     * @param name Optional legend label.
     * @return Owned profile.
     */
    [[nodiscard]] static ChartSeries Radar(
        std::initializer_list<double> values,
        std::string_view              name = {}) {
        return Radar(std::span(values.begin(), values.size()), name);
    }

    /**
     * @brief Pattern used to draw the series.
     */
    ChartType type_ = ChartType::LINE;

    /**
     * @brief Legend and tooltip name.
     */
    std::string name_;

    /**
     * @brief Points in source order. Line, area and bars require increasing x.
     */
    std::vector<ChartPoint> points_;

    /**
     * @brief Explicit sRGB color or no value to use the theme palette.
     */
    std::optional<SkColor> color_;
};

}

#endif
