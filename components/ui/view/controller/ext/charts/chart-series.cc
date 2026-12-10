/**
 * @file chart-series.cc
 * @brief Builds named series for the common chart assignment paths.
 */

#include "chart-series.h"

#include <utility>

namespace XOS::UI {
namespace {

/**
 * @brief Turn a contiguous array of values into an index-addressed series.
 * @param type Cartesian drawing strategy.
 * @param values Borrowed y coordinates.
 * @param name Optional legend label.
 * @return Owned series.
 */
ChartSeries MakeIndexed(ChartType type, std::span<const double> values, std::string_view name) {
    ChartSeries series{type, std::string(name)};
    series.points_.reserve(values.size());
    for (std::size_t index = 0; index < values.size(); ++index) {
        series.points_.push_back({static_cast<double>(index), values[index]});
    }
    return series;
}

}

/**
 * @brief Build an indexed line series.
 * @param values Borrowed y coordinates.
 * @param name Optional legend label.
 * @return Owned line series.
 */
ChartSeries ChartSeries::Line(std::span<const double> values, std::string_view name) {
    return MakeIndexed(ChartType::LINE, values, name);
}

/**
 * @brief Build an indexed filled line series.
 * @param values Borrowed y coordinates.
 * @param name Optional legend label.
 * @return Owned area series.
 */
ChartSeries ChartSeries::Area(std::span<const double> values, std::string_view name) {
    return MakeIndexed(ChartType::AREA, values, name);
}

/**
 * @brief Build an indexed column series.
 * @param values Borrowed y coordinates.
 * @param name Optional legend label.
 * @return Owned bar series.
 */
ChartSeries ChartSeries::Bars(std::span<const double> values, std::string_view name) {
    return MakeIndexed(ChartType::BAR, values, name);
}

/**
 * @brief Transfer Cartesian dots into a named scatter series.
 * @param points Owned point vector.
 * @param name Optional legend label.
 * @return Owned scatter series.
 */
ChartSeries ChartSeries::Scatter(std::vector<ChartPoint> points, std::string_view name) {
    return {ChartType::SCATTER, std::string(name), std::move(points)};
}

/**
 * @brief Build an indexed radar profile.
 * @param values Borrowed dimension values.
 * @param name Optional legend label.
 * @return Owned radar series.
 */
ChartSeries ChartSeries::Radar(std::span<const double> values, std::string_view name) {
    return MakeIndexed(ChartType::RADAR, values, name);
}

}
