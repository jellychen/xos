/**
 * @file charts-data.cc
 * @brief Validates and applies simple and advanced chart inputs.
 */

#include "charts.h"

#include "chart-plot.h"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace XOS::UI {
namespace {

constexpr double kLimit = 1e150;
using Error             = ChartDataResult::Error;

/**
 * @brief Validate an entire dataset before replacing the currently visible chart.
 * @param series Borrowed series.
 * @param categories Explicit category count, or zero for numeric data.
 * @return First validation failure or success.
 */
ChartDataResult ValidateSeries(std::span<const ChartSeries> series, std::size_t categories) {
    const bool radial = !series.empty() && Detail::IsRadial(series.front().type_);
    const bool radar  = !series.empty() && series.front().type_ == ChartType::RADAR;
    if (radar && categories < 3) {
        return {Error::INVALID_AXIS};
    }
    if (radial && series.size() != 1) {
        return {Error::INCOMPATIBLE_SERIES, 1};
    }
    if (radial && categories != 0) {
        return {Error::UNSUPPORTED_CATEGORY_AXIS, 0};
    }
    for (std::size_t index = 0; index < series.size(); ++index) {
        const auto& item = series[index];
        if (!Detail::IsCartesian(item.type_) && !Detail::IsRadial(item.type_) &&
            item.type_ != ChartType::RADAR) {
            return {Error::INVALID_TYPE, index};
        }
        if (Detail::IsRadial(item.type_) != radial || (item.type_ == ChartType::RADAR) != radar) {
            return {Error::INCOMPATIBLE_SERIES, index};
        }
        if (radar && item.points_.size() != categories) {
            return {Error::INVALID_AXIS, index};
        }
        for (std::size_t i = 0; i < item.points_.size(); ++i) {
            const auto& point = item.points_[i];
            if ((!std::isnan(point.y_) && !(std::abs(point.y_) <= kLimit)) ||
                (radial && point.y_ < 0) || (radar && !(point.y_ >= 0))) {
                return {Error::INVALID_VALUE, index, i};
            }
            if (!radial &&
                (!(std::abs(point.x_) <= kLimit) || (item.type_ != ChartType::SCATTER && i != 0 &&
                                                     point.x_ <= item.points_[i - 1].x_))) {
                return {Error::INVALID_X, index, i};
            }
            if (categories != 0 && (point.x_ < 0 || point.x_ >= static_cast<double>(categories) ||
                                    std::trunc(point.x_) != point.x_)) {
                return {Error::INVALID_CATEGORY_INDEX, index, i};
            }
        }
    }
    return {};
}

/**
 * @brief Copy named values into canonical radial items.
 * @param type Pie or donut.
 * @param slices Borrowed named values.
 * @param name Optional accessible series name.
 * @return Owned series.
 */
ChartSeries MakeSlices(ChartType type, std::span<const ChartSlice> slices, std::string_view name) {
    ChartSeries series{type, std::string(name)};
    series.points_.reserve(slices.size());
    for (const auto& slice : slices) {
        series.points_.push_back({0., slice.value_, slice.name_});
    }
    return series;
}

}

/**
 * @brief Install new series while preserving independently assigned category labels.
 * @param series Owned series to apply.
 * @return True if the series passed validation.
 */
bool Charts::SetSeries(std::vector<ChartSeries> series) {
    if (!ValidateSeries(series, 0)) {
        return false;
    }
    InstallSeries(std::move(series));
    return true;
}

/**
 * @brief Validate and atomically replace series and labels.
 * @param series Owned series to apply.
 * @param categories Owned labels or empty for a numeric axis.
 * @return Validation result.
 */
ChartDataResult Charts::SetData(
    std::vector<ChartSeries> series,
    std::vector<std::string> categories) {
    const auto result = ValidateSeries(series, categories.size());
    if (result) {
        InstallSeries(std::move(series), std::move(categories));
    }
    return result;
}

/**
 * @brief Commit validated input after allocating the matching legend mask.
 * @param series Owned series.
 * @param categories Optional replacement for the previous category labels.
 */
void Charts::InstallSeries(
    std::vector<ChartSeries>                series,
    std::optional<std::vector<std::string>> categories) {
    const auto        count = !series.empty() && Detail::IsRadial(series.front().type_)
                                  ? series.front().points_.size()
                                  : series.size();
    std::vector<bool> visible(count, true);
    visible_ = std::move(visible);
    series_  = std::move(series);
    links_.clear();
    link_offsets_.clear();
    topological_.clear();
    if (categories) {
        categories_ = std::move(*categories);
    }
    ++data_revision_;
    first_ = 0;
    end_   = 1;
    InvalidatePlot();
    InvalidateAccessibilityTree();
}

/**
 * @brief Transfer a single series without copying its point buffer.
 * @param series Owned series.
 * @param categories Owned axis labels.
 * @return Validation result.
 */
ChartDataResult Charts::SetSingleSeries(ChartSeries series, std::vector<std::string> categories) {
    std::vector<ChartSeries> data;
    data.push_back(std::move(series));
    return SetData(std::move(data), std::move(categories));
}

/**
 * @brief Replace the chart with an indexed line.
 * @param values Borrowed y values.
 * @param name Optional display name.
 * @param categories Owned category labels.
 * @return Validation result.
 */
ChartDataResult Charts::SetLine(
    std::span<const double>  values,
    std::string_view         name,
    std::vector<std::string> categories) {
    return SetSingleSeries(ChartSeries::Line(values, name), std::move(categories));
}

/**
 * @brief Replace the chart with an indexed area.
 * @param values Borrowed y values.
 * @param name Optional display name.
 * @param categories Owned category labels.
 * @return Validation result.
 */
ChartDataResult Charts::SetArea(
    std::span<const double>  values,
    std::string_view         name,
    std::vector<std::string> categories) {
    return SetSingleSeries(ChartSeries::Area(values, name), std::move(categories));
}

/**
 * @brief Replace the chart with indexed bars.
 * @param values Borrowed y values.
 * @param name Optional display name.
 * @param categories Owned category labels.
 * @return Validation result.
 */
ChartDataResult Charts::SetBars(
    std::span<const double>  values,
    std::string_view         name,
    std::vector<std::string> categories) {
    return SetSingleSeries(ChartSeries::Bars(values, name), std::move(categories));
}

/**
 * @brief Transfer points to a Cartesian scatter plot.
 * @param points Owned Cartesian data.
 * @param name Optional display name.
 * @return Validation result.
 */
ChartDataResult Charts::SetScatter(std::vector<ChartPoint> points, std::string_view name) {
    return SetSingleSeries(ChartSeries::Scatter(std::move(points), name));
}

/**
 * @brief Replace the chart with a pie.
 * @param slices Borrowed named values.
 * @param name Optional series name.
 * @return Validation result.
 */
ChartDataResult Charts::SetPie(std::span<const ChartSlice> slices, std::string_view name) {
    return SetSingleSeries(MakeSlices(ChartType::PIE, slices, name));
}

/**
 * @brief Replace the chart with a donut.
 * @param slices Borrowed named values.
 * @param name Optional series name.
 * @return Validation result.
 */
ChartDataResult Charts::SetDonut(std::span<const ChartSlice> slices, std::string_view name) {
    return SetSingleSeries(MakeSlices(ChartType::DONUT, slices, name));
}

/**
 * @brief Install a reading within a validated angular gauge interval.
 * @param value Reading.
 * @param minimum Lower bound.
 * @param maximum Upper bound.
 * @param name Optional reading label.
 * @return Validation result.
 */
ChartDataResult
Charts::SetGauge(double value, double minimum, double maximum, std::string_view name) {
    if (!(std::abs(minimum) <= kLimit && std::abs(maximum) <= kLimit && minimum < maximum)) {
        return {Error::INVALID_AXIS};
    }
    if (!(value >= minimum && value <= maximum)) {
        return {Error::INVALID_VALUE, 0, 0};
    }
    std::vector<ChartSeries> series;
    series.push_back({ChartType::GAUGE, std::string(name), {{0., value, std::string(name)}}});
    InstallSeries(std::move(series), std::vector<std::string>{});
    gauge_minimum_ = minimum;
    gauge_maximum_ = maximum;
    return {};
}

/**
 * @brief Validate edges, build compact adjacency ranges, and commit the network.
 * @param type Requested relationship or hierarchy renderer.
 * @param nodes Owned labels and node weights.
 * @param links Owned link list.
 * @return Validation result.
 */
ChartDataResult
Charts::SetNetwork(ChartType type, std::vector<ChartNode> nodes, std::vector<ChartLink> links) {
    if (type < ChartType::TREE || type > ChartType::SANKEY) {
        return {Error::INVALID_TYPE};
    }
    const bool  hierarchy = type == ChartType::TREE || type == ChartType::TREEMAP;
    const bool  acyclic   = hierarchy || type == ChartType::SANKEY;
    ChartSeries series{type};
    series.points_.reserve(nodes.size());
    for (std::size_t index = 0; index < nodes.size(); ++index) {
        auto& node = nodes[index];
        if (!(node.value_ >= 0 && node.value_ <= kLimit)) {
            return {Error::INVALID_VALUE, 0, index};
        }
        series.points_.push_back({0., node.value_, std::move(node.name_)});
    }
    std::vector<std::size_t> offsets(nodes.size() + 1);
    std::vector<std::size_t> incoming(acyclic ? nodes.size() : 0);
    for (std::size_t index = 0; index < links.size(); ++index) {
        const auto& link = links[index];
        if (link.source_ >= nodes.size() || link.target_ >= nodes.size() ||
            !(link.value_ > 0 && link.value_ <= kLimit)) {
            return {Error::INVALID_LINK, 0, index};
        }
        ++offsets[link.source_ + 1];
        if (acyclic && ++incoming[link.target_] > 1 && hierarchy) {
            return {Error::MULTIPLE_PARENTS, 0, index};
        }
    }
    std::partial_sum(offsets.begin(), offsets.end(), offsets.begin());
    std::stable_sort(links.begin(), links.end(), [](const auto& a, const auto& b) {
        return a.source_ < b.source_;
    });
    std::vector<std::size_t> order;
    if (acyclic) {
        order.reserve(nodes.size());
        for (std::size_t node = 0; node < nodes.size(); ++node) {
            if (incoming[node] == 0) {
                order.push_back(node);
            }
        }
        for (std::size_t index = 0; index < order.size(); ++index) {
            const auto node = order[index];
            for (auto edge = offsets[node]; edge < offsets[node + 1]; ++edge) {
                const auto target = links[edge].target_;
                if (--incoming[target] == 0) {
                    order.push_back(target);
                }
            }
        }
        if (order.size() != nodes.size()) {
            return {Error::CYCLIC_LINKS};
        }
    }
    std::vector<ChartSeries> data;
    data.push_back(std::move(series));
    InstallSeries(std::move(data), std::vector<std::string>{});
    links_        = std::move(links);
    link_offsets_ = std::move(offsets);
    topological_  = std::move(order);
    return {};
}

/**
 * @brief Restore the empty chart while retaining presentation settings.
 */
void Charts::ClearData() {
    InstallSeries({}, std::vector<std::string>{});
}

/**
 * @brief Read canonical series without copying the data.
 * @return Borrowed series until data replacement.
 */
std::span<const ChartSeries> Charts::GetSeries() const noexcept {
    return series_;
}

/**
 * @brief Resolve an item index without copying its data or label.
 * @param item Source series and point indices.
 * @return Borrowed canonical point, or null outside the dataset.
 */
const ChartPoint* Charts::GetPoint(ChartItem item) const noexcept {
    if (item.series_ >= series_.size()) {
        return nullptr;
    }
    const auto& points = series_[item.series_].points_;
    return item.point_ < points.size() ? &points[item.point_] : nullptr;
}

/**
 * @brief Update labels independently for existing clients.
 * @param categories Owned category labels.
 */
void Charts::SetCategories(std::vector<std::string> categories) {
    categories_ = std::move(categories);
    InvalidatePlot();
}

}
