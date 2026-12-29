/**
 * @file charts.h
 * @brief Skia chart view with theme, axes, interaction and typed data.
 */

#ifndef NXR_UI_CHARTS_H
#define NXR_UI_CHARTS_H

#include "chart-data-result.h"
#include "chart-item.h"
#include "chart-link.h"
#include "chart-node.h"
#include "chart-series.h"
#include "chart-slice.h"
#include "../../../base/element.h"

#include <functional>
#include <initializer_list>
#include <span>
#include <utility>

namespace XOS::UI {

namespace Detail {
class ChartPlot;
}

/**
 * @brief Displays Cartesian series or a pie or donut with pixel-independent hit testing.
 * @details Use on the UI thread. A chart owns its data and caches its static Skia commands.
 */
class Charts final : public Element {
public:

    /**
     * @brief Construct an empty chart.
     */
    Charts();

    /**
     * @brief Release the cached scene.
     */
    ~Charts() override;

    /**
     * @brief Replace the data. Pie and donut each occupy the entire chart.
     * @param series Owned series in drawing and legend order.
     * @return False for incompatible kinds, unsorted line/bar inputs or invalid numeric data.
     */
    bool SetSeries(std::vector<ChartSeries> series);

    /**
     * @brief Replace series and categories together after validating the entire input.
     * @param series Owned series in legend and drawing order.
     * @param categories Owned x-axis labels, or empty for a numeric axis.
     * @return Result with the location of the first invalid item. Errors leave the chart intact.
     */
    [[nodiscard]] ChartDataResult SetData(
        std::vector<ChartSeries> series,
        std::vector<std::string> categories = {});

    /**
     * @brief Plot a line series using consecutive x coordinates starting at zero.
     * @param values Borrowed y coordinates.
     * @param name Optional legend label.
     * @param categories Owned labels, or empty for a numeric index axis.
     * @return Data assignment result.
     */
    [[nodiscard]] ChartDataResult SetLine(
        std::span<const double>  values,
        std::string_view         name       = {},
        std::vector<std::string> categories = {});

    /**
     * @brief Plot a line series from a braced list.
     * @param values Borrowed list of y coordinates.
     * @param name Optional legend label.
     * @param categories Owned labels, or empty for a numeric index axis.
     * @return Data assignment result.
     */
    [[nodiscard]] ChartDataResult SetLine(
        std::initializer_list<double> values,
        std::string_view              name       = {},
        std::vector<std::string>      categories = {}) {
        return SetLine(std::span(values.begin(), values.size()), name, std::move(categories));
    }

    /**
     * @brief Plot a area series using consecutive x coordinates starting at zero.
     * @param values Borrowed y coordinates.
     * @param name Optional legend label.
     * @param categories Owned labels, or empty for a numeric index axis.
     * @return Data assignment result.
     */
    [[nodiscard]] ChartDataResult SetArea(
        std::span<const double>  values,
        std::string_view         name       = {},
        std::vector<std::string> categories = {});

    /**
     * @brief Plot a area series from a braced list.
     * @param values Borrowed list of y coordinates.
     * @param name Optional legend label.
     * @param categories Owned labels, or empty for a numeric index axis.
     * @return Data assignment result.
     */
    [[nodiscard]] ChartDataResult SetArea(
        std::initializer_list<double> values,
        std::string_view              name       = {},
        std::vector<std::string>      categories = {}) {
        return SetArea(std::span(values.begin(), values.size()), name, std::move(categories));
    }

    /**
     * @brief Plot a bar series using consecutive x coordinates starting at zero.
     * @param values Borrowed y coordinates.
     * @param name Optional legend label.
     * @param categories Owned labels, or empty for a numeric index axis.
     * @return Data assignment result.
     */
    [[nodiscard]] ChartDataResult SetBars(
        std::span<const double>  values,
        std::string_view         name       = {},
        std::vector<std::string> categories = {});

    /**
     * @brief Plot a bar series from a braced list.
     * @param values Borrowed list of y coordinates.
     * @param name Optional legend label.
     * @param categories Owned labels, or empty for a numeric index axis.
     * @return Data assignment result.
     */
    [[nodiscard]] ChartDataResult SetBars(
        std::initializer_list<double> values,
        std::string_view              name       = {},
        std::vector<std::string>      categories = {}) {
        return SetBars(std::span(values.begin(), values.size()), name, std::move(categories));
    }

    /**
     * @brief Plot Cartesian points in any order, retaining the moved point allocation.
     * @param points Owned point vector.
     * @param name Optional legend label.
     * @return Data assignment result.
     */
    [[nodiscard]] ChartDataResult SetScatter(
        std::vector<ChartPoint> points,
        std::string_view        name = {});

    /**
     * @brief Plot a pie from named values.
     * @param slices Borrowed labels and values, copied into the chart on success.
     * @param name Optional series name used as an accessibility summary.
     * @return Data assignment result.
     */
    [[nodiscard]] ChartDataResult SetPie(
        std::span<const ChartSlice> slices,
        std::string_view            name = {});

    /**
     * @brief Plot a pie from a braced list of named values.
     * @param slices Borrowed slice input.
     * @param name Optional series name used as an accessibility summary.
     * @return Data assignment result.
     */
    [[nodiscard]] ChartDataResult SetPie(
        std::initializer_list<ChartSlice> slices,
        std::string_view                  name = {}) {
        return SetPie(std::span(slices.begin(), slices.size()), name);
    }

    /**
     * @brief Plot a donut from named values.
     * @param slices Borrowed labels and values, copied into the chart on success.
     * @param name Optional series name used as an accessibility summary.
     * @return Data assignment result.
     */
    [[nodiscard]] ChartDataResult SetDonut(
        std::span<const ChartSlice> slices,
        std::string_view            name = {});

    /**
     * @brief Plot a donut from a braced list of named values.
     * @param slices Borrowed slice input.
     * @param name Optional series name used as an accessibility summary.
     * @return Data assignment result.
     */
    [[nodiscard]] ChartDataResult SetDonut(
        std::initializer_list<ChartSlice> slices,
        std::string_view                  name = {}) {
        return SetDonut(std::span(slices.begin(), slices.size()), name);
    }

    /**
     * @brief Plot a single radar profile.
     * @param dimensions Owned axis labels, with at least three entries.
     * @param values Borrowed values in the same order as the labels.
     * @param name Optional legend title.
     * @return Validation result.
     */
    [[nodiscard]] ChartDataResult SetRadar(
        std::vector<std::string>      dimensions,
        std::initializer_list<double> values,
        std::string_view              name = {}) {
        return SetSingleSeries(ChartSeries::Radar(values, name), std::move(dimensions));
    }

    /**
     * @brief Display one value in an angular gauge.
     * @param value Reading within the inclusive bounds.
     * @param minimum Lower bound.
     * @param maximum Upper bound greater than the minimum.
     * @param name Optional reading label.
     * @return Validation result.
     */
    [[nodiscard]] ChartDataResult
    SetGauge(double value, double minimum = 0., double maximum = 100., std::string_view name = {});

    /**
     * @brief Set the input for a tree, treemap, graph, chord, or Sankey diagram.
     * @param type One of the five supported network or hierarchy types.
     * @param nodes Owned nodes in source order.
     * @param links Owned links addressed by node index.
     * @return Validation result. Hierarchies require single parents; Sankey requires a DAG.
     */
    [[nodiscard]] ChartDataResult
    SetNetwork(ChartType type, std::vector<ChartNode> nodes, std::vector<ChartLink> links);

    /**
     * @brief Plot a tree diagram.
     * @param nodes Owned nodes in source order.
     * @param links Owned links using zero-based node indices.
     * @return Validation result.
     */
    [[nodiscard]] ChartDataResult SetTree(
        std::vector<ChartNode> nodes,
        std::vector<ChartLink> links) {
        return SetNetwork(ChartType::TREE, std::move(nodes), std::move(links));
    }

    /**
     * @brief Plot a treemap diagram.
     * @param nodes Owned nodes in source order.
     * @param links Owned links using zero-based node indices.
     * @return Validation result.
     */
    [[nodiscard]] ChartDataResult SetTreemap(
        std::vector<ChartNode> nodes,
        std::vector<ChartLink> links) {
        return SetNetwork(ChartType::TREEMAP, std::move(nodes), std::move(links));
    }

    /**
     * @brief Plot a graph diagram.
     * @param nodes Owned nodes in source order.
     * @param links Owned links using zero-based node indices.
     * @return Validation result.
     */
    [[nodiscard]] ChartDataResult SetGraph(
        std::vector<ChartNode> nodes,
        std::vector<ChartLink> links) {
        return SetNetwork(ChartType::GRAPH, std::move(nodes), std::move(links));
    }

    /**
     * @brief Plot a chord diagram.
     * @param nodes Owned nodes in source order.
     * @param links Owned links using zero-based node indices.
     * @return Validation result.
     */
    [[nodiscard]] ChartDataResult SetChord(
        std::vector<ChartNode> nodes,
        std::vector<ChartLink> links) {
        return SetNetwork(ChartType::CHORD, std::move(nodes), std::move(links));
    }

    /**
     * @brief Plot a sankey diagram.
     * @param nodes Owned nodes in source order.
     * @param links Owned links using zero-based node indices.
     * @return Validation result.
     */
    [[nodiscard]] ChartDataResult SetSankey(
        std::vector<ChartNode> nodes,
        std::vector<ChartLink> links) {
        return SetNetwork(ChartType::SANKEY, std::move(nodes), std::move(links));
    }

    /**
     * @brief Remove the series and category labels while keeping presentation settings.
     */
    void ClearData();

    /**
     * @brief Read the canonical chart data.
     * @return Borrowed series until the next successful data replacement.
     */
    [[nodiscard]] std::span<const ChartSeries> GetSeries() const noexcept;

    /**
     * @brief Read the label, x and y of a selected item.
     * @param item Source item returned by picking or activation.
     * @return Borrowed point until the next data replacement, or null for invalid indices.
     */
    [[nodiscard]] const ChartPoint* GetPoint(ChartItem item) const noexcept;

    /**
     * @brief Set the displayed title and accessibility summary.
     * @param title Display text, or empty to hide it.
     */
    void SetTitle(std::string_view title);

    /**
     * @brief Set the placeholder drawn in an empty plot.
     * @param text Display text, or empty to omit the placeholder.
     */
    void SetEmptyText(std::string_view text);

    /**
     * @brief Show or hide the interactive legend.
     * @param enabled Whether to draw legend entries.
     */
    void SetLegendEnabled(bool enabled) noexcept;

    /**
     * @brief Enable or hide hover tooltips.
     * @param enabled Whether to draw tooltips.
     */
    void SetTooltipEnabled(bool enabled) noexcept;

    /**
     * @brief Enable wheel zoom only over a Cartesian plot.
     * @param enabled Whether to handle wheel zoom.
     */
    void SetWheelZoomEnabled(bool enabled) noexcept;

    /**
     * @brief Switch between grouped and positive/negative stacked columns.
     * @param stacked Whether to stack columns.
     */
    void SetStackedBars(bool stacked) noexcept;

    /**
     * @brief Replace the series and slice palette.
     * @param colors Owned colors, or empty to restore the default palette.
     */
    void SetPalette(std::vector<SkColor> colors);

    /**
     * @brief Register a typed callback for a successfully activated item.
     * @param handler Receives original item indices. An empty function disconnects it.
     * @details A prevented DOM item-activated event cancels this callback.
     */
    void SetOnItemActivated(std::function<void(ChartItem)> handler);

    /**
     * @brief Restore the complete horizontal domain.
     */
    void ResetZoom();

    /**
     * @brief Set zero-based categorical x labels, or pass an empty vector for numeric x.
     * @param categories Owned labels in index order.
     */
    void SetCategories(std::vector<std::string> categories);

    /**
     * @brief Show or hide a series or, for radial charts, a slice via its legend identity.
     * @param index Series or slice index.
     * @param visible Whether the entry participates in drawing and auto-scaling.
     * @return True for a known entry.
     */
    bool SetLegendVisible(std::size_t index, bool visible);

    /**
     * @brief Set the visible fraction of the Cartesian x domain.
     * @param first Inclusive start in the range [0, 1).
     * @param end End in the range (0, 1].
     * @return True for a valid interval. Call with [0, 1] to reset the viewport.
     */
    bool SetXWindow(double first, double end);

    /**
     * @brief Resolve a plot mark at a position in local logical pixels.
     * @param position Element-local logical coordinates.
     * @return Source datum when a mark was hit.
     */
    [[nodiscard]] std::optional<ChartItem> Pick(SkPoint position);

    /**
     * @brief Apply XML and theme properties, then fall back to shared attributes.
     * @param name Property name.
     * @param value Property token.
     * @return True for an accepted property.
     */
    bool SetAttribute(std::string_view name, std::string_view value) override;

protected:

    /**
     * @brief Identifies the chart summary to assistive clients.
     * @return Role reported to the native accessibility bridge.
     */
    [[nodiscard]] AccessibilityRole GetAccessibilityRole() const noexcept override;

    /**
     * @brief Publishes the resolved title or computed series names.
     * @param node Node being processed in the hierarchy.
     */
    void DescribeAccessibility(AccessibilityNode& node) const override;

    /**
     * @brief Displays the chart and current interaction overlay.
     * @param canvas Canvas borrowed for the drawing operation.
     * @param bounds Rectangle delimiting the operation.
     */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override;

    /**
     * @brief Handles hover, activation, legend clicks and opt-in wheel zoom.
     * @param event Input or control event being dispatched.
     * @return True if the control handled the pointer event.
     */
    bool OnPointer(const PointerEvent& event) override;

    /**
     * @brief Supplies the base arrow for region-aware cursor routing.
     * @return Default arrow.
     */
    [[nodiscard]] CursorKind GetDefaultCursorKind() const noexcept override;

    /**
     * @brief Uses a hand only for a clickable mark or legend entry.
     * @param position Current position in local logical pixels.
     * @param captured Whether the chart owns the active pointer gesture.
     * @return Platform-independent cursor shape.
     */
    [[nodiscard]] CursorKind GetDefaultCursorKindAt(SkPoint position, bool captured)
        const noexcept override;

    /**
     * @brief Clears transient hover when leaving the chart.
     */
    void OnPointerLeave() noexcept override;

private:

    friend class Detail::ChartPlot;

    /**
     * @brief Apply validated series and reset interactions associated with the previous data.
     * @param series Owned validated data.
     * @param categories Optional replacement for the axis labels.
     */
    void InstallSeries(
        std::vector<ChartSeries>                series,
        std::optional<std::vector<std::string>> categories = {});

    /**
     * @brief Install one series without copying its point storage.
     * @param series Owned series.
     * @param categories Owned axis labels.
     * @return Data assignment result.
     */
    [[nodiscard]] ChartDataResult SetSingleSeries(
        ChartSeries              series,
        std::vector<std::string> categories = {});

    /**
     * @brief Emit the activation through the DOM, then invoke the registered typed callback.
     * @param item Source item in the active dataset.
     */
    void ActivateItem(ChartItem item);

    /**
     * @brief Replaceable typed activation handler retained while dispatching.
     */
    std::shared_ptr<const std::function<void(ChartItem)>> on_item_activated_;

    /**
     * @brief Identifies data replacements made while routing an activation.
     */
    std::size_t data_revision_ = 0;

    /**
     * @brief Rebuilds metadata and Skia commands when settings or size change.
     * @param bounds Rectangle delimiting the operation.
     */
    void EnsurePlot(const SkRect& bounds);

    /**
     * @brief Clears stale picking and requests a fresh chart paint.
     */
    void InvalidatePlot() noexcept;

    /**
     * @brief Chart series owned by the view.
     */
    std::vector<ChartSeries> series_;

    /**
     * @brief Network links grouped by source node for stable adjacency lookup.
     */
    std::vector<ChartLink> links_;

    /**
     * @brief Start of each node's outgoing links, with a final end sentinel.
     */
    std::vector<std::size_t> link_offsets_;

    /**
     * @brief Topological order for hierarchy and flow charts.
     */
    std::vector<std::size_t> topological_;

    /**
     * @brief Lower gauge limit.
     */
    double gauge_minimum_ = 0;

    /**
     * @brief Upper gauge limit.
     */
    double gauge_maximum_ = 100;

    /**
     * @brief Optional category labels.
     */
    std::vector<std::string> categories_;

    /**
     * @brief Visibility mask indexed by legend entry.
     */
    std::vector<bool> visible_;

    /**
     * @brief Optional palette shared by both Cartesian series and radial slices.
     */
    std::vector<SkColor> palette_;

    /**
     * @brief Current plot recording and hit geometry.
     */
    std::unique_ptr<Detail::ChartPlot> plot_;

    /**
     * @brief Current hovered item.
     */
    std::optional<ChartItem> hovered_;

    /**
     * @brief Point where the current click began, if any.
     */
    std::optional<ChartItem> pressed_;

    /**
     * @brief Legend identity where the current click began, if any.
     */
    std::optional<std::size_t> pressed_legend_;

    /**
     * @brief Pointer position for tooltip placement.
     */
    SkPoint pointer_ = {};

    /**
     * @brief Chart title resolved by the XML builder.
     */
    std::string title_;

    /**
     * @brief Text shown for an empty plot.
     */
    std::string empty_text_;

    /**
     * @brief Axis and label ink.
     */
    SkColor ink_ = 0xFF526071;

    /**
     * @brief Subtle grid lines.
     */
    SkColor grid_ = 0xFFDDE2EA;

    /**
     * @brief Tooltip panel fill.
     */
    SkColor tooltip_color_ = 0xFFF8FAFC;

    /**
     * @brief Start of the visible x interval.
     */
    double first_ = 0;

    /**
     * @brief End of the visible x interval.
     */
    double end_ = 1;

    /**
     * @brief True when positive and negative bar segments stack separately.
     */
    bool stack_bars_ = false;

    /**
     * @brief True when legend entries are presented.
     */
    bool legend_ = true;

    /**
     * @brief True when hovering a datum draws a tooltip.
     */
    bool tooltip_ = true;

    /**
     * @brief True when the chart consumes the wheel to zoom inside the plot.
     */
    bool wheel_zoom_ = false;
};

}

#endif
