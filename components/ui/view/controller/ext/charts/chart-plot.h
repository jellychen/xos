/**
 * @file chart-plot.h
 * @brief Cached Skia commands, scales and hit geometry for Charts.
 */

#ifndef NXR_UI_CHART_PLOT_H
#define NXR_UI_CHART_PLOT_H

#include "chart-item.h"
#include "chart-series.h"
#include "../../../../renderer/canvas-layer.h"

#include "include/core/SkPicture.h"
#include "include/core/SkSize.h"

namespace skia::textlayout {
class Paragraph;
}

namespace XOS::UI {

class Charts;

namespace Detail {

/**
 * @brief Retains one layout's static chart drawing and local picking geometry.
 */
class ChartPlot final {
public:

    /**
     * @brief Records the plot from the view's immutable configuration.
     * @param view View involved in this operation.
     * @param bounds Rectangle delimiting the operation.
     */
    ChartPlot(const Charts& view, SkRect bounds);

    /**
     * @brief Release cached labels and device-local geometry.
     */
    ~ChartPlot();

    /**
     * @brief Queries Cartesian marks or the angular intervals of the radial chart.
     * @param point Position to test in the target coordinate space.
     * @return The matching value, or no value if unavailable.
     */
    [[nodiscard]] std::optional<ChartItem> Pick(SkPoint point) const noexcept;

    /**
     * @brief Returns the legend entry under a local point, including hidden entries.
     * @param point Position to test in the target coordinate space.
     * @return The matching position, or no value if unavailable.
     */
    [[nodiscard]] std::optional<std::size_t> PickLegend(SkPoint point) const noexcept;

    /**
     * @brief Replays the chart and draws transient feedback for one hovered item.
     * @param canvas Canvas borrowed for the drawing operation.
     * @param view View involved in this operation.
     * @param item Item.
     * @param pointer Whether focus was requested by a pointer.
     */
    void Paint(
        SkCanvas&                       canvas,
        const Charts&                   view,
        const std::optional<ChartItem>& item,
        SkPoint                         pointer) const;

    /**
     * @brief Returns the geometry used to normalize wheel zoom.
     * @return The current plot bounds.
     */
    [[nodiscard]] SkRect GetPlotBounds() const noexcept;

    /**
     * @brief Tests whether the cached drawing matches the new viewport.
     * @param bounds Rectangle delimiting the operation.
     * @return True when the input matches the shortcut.
     */
    [[nodiscard]] bool Matches(SkRect bounds) const noexcept;

private:

    /**
     * @brief Exact source identity and screen-space bounds for picking.
     */
    struct Mark {
        /**
         * @brief Index of the datum before filtering and zoom.
         */
        ChartItem item_;

        /**
         * @brief Cartesian picking bounds.
         */
        SkRect bounds_;

        /**
         * @brief Radial start angle, clockwise from twelve o'clock.
         */
        double start_ = 0;

        /**
         * @brief Radial end angle.
         */
        double end_ = 0;
    };

    /**
     * @brief Draws the title and legend and reserves their shared vertical space.
     * @param canvas Canvas borrowed for the drawing operation.
     * @param view View involved in this operation.
     */
    void DrawHeader(SkCanvas& canvas, const Charts& view);

    /**
     * @brief Builds the axis domain and draws the Cartesian series.
     * @param canvas Canvas borrowed for the drawing operation.
     * @param view View involved in this operation.
     */
    void DrawCartesian(SkCanvas& canvas, const Charts& view);

    /**
     * @brief Draws one pie or donut and stores the painted sector intervals.
     * @param canvas Canvas borrowed for the drawing operation.
     * @param view View involved in this operation.
     */
    void DrawRadial(SkCanvas& canvas, const Charts& view);

    /**
     * @brief Record a multi-profile radar on concentric rings.
     * @param canvas Borrowed destination.
     * @param view Chart containing validated data.
     */
    void DrawRadar(SkCanvas& canvas, const Charts& view);

    /**
     * @brief Paint the value and progress on the angular gauge.
     * @param canvas Borrowed destination.
     * @param view Chart containing validated data.
     */
    void DrawGauge(SkCanvas& canvas, const Charts& view);

    /**
     * @brief Draw the validated hierarchy or network using its layout strategy.
     * @param canvas Borrowed destination.
     * @param view Chart containing validated data.
     */
    void DrawNetwork(SkCanvas& canvas, const Charts& view);

    /**
     * @brief Lay out the nodes of a hierarchy across depth columns.
     * @param canvas Borrowed destination.
     * @param view Chart containing validated data.
     */
    void DrawTree(SkCanvas& canvas, const Charts& view);

    /**
     * @brief Partition nested rectangles by child weight.
     * @param canvas Borrowed destination.
     * @param view Chart containing validated data.
     */
    void DrawTreemap(SkCanvas& canvas, const Charts& view);

    /**
     * @brief Place graph nodes radially and paint network links.
     * @param canvas Borrowed destination.
     * @param view Chart containing validated data.
     */
    void DrawGraph(SkCanvas& canvas, const Charts& view);

    /**
     * @brief Allocate weighted arcs and ribbons on a common circle.
     * @param canvas Borrowed destination.
     * @param view Chart containing validated data.
     */
    void DrawChord(SkCanvas& canvas, const Charts& view);

    /**
     * @brief Allocate weighted node slots and ribbons across depth columns.
     * @param canvas Borrowed destination.
     * @param view Chart containing validated data.
     */
    void DrawSankey(SkCanvas& canvas, const Charts& view);

    /**
     * @brief Resolves an explicit series color or the theme's default palette.
     * @param view View involved in this operation.
     * @param index Zero-based position in the collection.
     * @return Color selected for drawing.
     */
    [[nodiscard]] static SkColor Color(const Charts& view, std::size_t index) noexcept;

    /**
     * @brief Add a clipped mark to the wide-mark or point hit index.
     * @param item Source data identity.
     * @param bounds Local hit bounds before clipping.
     * @param small True when the mark fits within the point grid's search radius.
     */
    void RecordMark(ChartItem item, SkRect bounds, bool small = false);

    /**
     * @brief Locate the point-grid cell of a chart coordinate.
     * @param point Position in local logical pixels.
     * @return Clamped grid column and row.
     */
    [[nodiscard]] SkIPoint PointCell(SkPoint point) const noexcept;

    /**
     * @brief Composite static pixels on the active CPU or GPU device when worthwhile.
     * @param canvas Borrowed destination.
     */
    void PaintBase(SkCanvas& canvas) const;

    /**
     * @brief Element-local logical viewport.
     */
    SkRect bounds_;

    /**
     * @brief Mark and axis viewport inside the title and legend.
     */
    SkRect plot_;

    /**
     * @brief Static CPU/GPU-neutral Skia commands.
     */
    sk_sp<SkPicture> picture_;

    /**
     * @brief Lazily rasterized dense plot, with no pointer overlays.
     */
    mutable CanvasLayer static_layer_;

    /**
     * @brief Item represented by the last shaped tooltip paragraph.
     */
    mutable std::optional<ChartItem> tooltip_item_;

    /**
     * @brief Cached tooltip text, independent of pointer location within the item.
     */
    mutable std::unique_ptr<skia::textlayout::Paragraph> tooltip_text_;

    /**
     * @brief Whether this plot contains enough geometry to justify one cached surface.
     */
    bool dense_ = false;

    /**
     * @brief Legend rectangles in data order.
     */
    std::vector<SkRect> legend_;

    /**
     * @brief Marks sorted by x center for Cartesian picking, or by sector angle.
     */
    std::vector<Mark> marks_;

    /**
     * @brief Batches of small point marks indexed by both screen coordinates.
     */
    std::vector<std::vector<Mark>> point_buckets_;

    /**
     * @brief Grid dimensions, bounded at 64 cells per axis.
     */
    SkISize point_grid_ = {};

    /**
     * @brief Outer pie radius in logical pixels, zero for Cartesian charts.
     */
    float radius_ = 0;

    /**
     * @brief Hole radius for donut picking.
     */
    float hole_ = 0;

    /**
     * @brief Largest horizontal distance a Cartesian hit can have from its mark center.
     */
    float hit_width_ = 0;

    /**
     * @brief Whether the viewport contains data, including unpickable crossing segments.
     */
    bool has_data_ = false;
};

/**
 * @brief Test whether the series uses ordinary x and y axes.
 * @param type Chart series type.
 * @return True for line, area, bar and scatter.
 */
[[nodiscard]] constexpr bool IsCartesian(ChartType type) noexcept {
    return type >= ChartType::LINE && type <= ChartType::SCATTER;
}

/**
 * @brief Returns true for the two exclusive radial series.
 * @param type Kind of event or operation.
 * @return True when the target is radial.
 */
[[nodiscard]] bool IsRadial(ChartType type) noexcept;

}

}

#endif
