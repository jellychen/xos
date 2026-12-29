/**
 * @file charts.cc
 * @brief Hosts typed Skia charts in the UI event and theme system.
 */

#include "charts.h"

#include "chart-plot.h"
#include "../../../attr/attributes.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace XOS::UI {
namespace {

constexpr char   kTitle[]        = "title";
constexpr char   kEmptyText[]    = "empty-text";
constexpr char   kLegend[]       = "legend";
constexpr char   kTooltip[]      = "tooltip";
constexpr char   kWheelZoom[]    = "wheel-zoom";
constexpr char   kStackBars[]    = "stack-bars";
constexpr char   kInk[]          = "chart-text-color";
constexpr char   kGrid[]         = "chart-grid-color";
constexpr char   kTooltipColor[] = "chart-tooltip-color";
constexpr char   kPalette[]      = "chart-palette";
constexpr char   kEmpty[]        = "No data";
constexpr char   kActivate[]     = "item-activated";
constexpr char   kLegendChange[] = "legend-changed";
constexpr char   kZoomChange[]   = "zoom-changed";
constexpr char   kSeparator[]    = ":";
constexpr double kMinWindow      = 1e-6;

}

/**
 * @brief Creates a view with no plot or native resources.
 */
Charts::Charts() : Element(true, false), empty_text_(kEmpty) {
    EditLayout([](YGNodeRef node) { YGNodeStyleSetMinHeight(node, 84); });
}

/**
 * @brief Releases the plot recording and its data.
 */
Charts::~Charts() = default;

/**
 * @brief Updates one legend entry and emits the matching DOM event.
 * @param index Zero-based position in the collection.
 * @param visible Whether the target should be displayed.
 * @return True if the change to legend visible was accepted.
 */
bool Charts::SetLegendVisible(std::size_t index, bool visible) {
    if (index >= visible_.size()) {
        return false;
    }
    if (visible_[index] != visible) {
        visible_[index] = visible;
        InvalidatePlot();
        if (HasEventSubscriber(kLegendChange)) {
            static_cast<void>(EmitEvent(kLegendChange, std::to_string(index)));
        }
    }
    return true;
}

/**
 * @brief Changes the x viewport as a fraction of the complete domain.
 * @param first First entry in the range.
 * @param end End for x window.
 * @return True if the change to x window was accepted.
 */
bool Charts::SetXWindow(double first, double end) {
    if (!(first >= 0 && end <= 1 && end - first >= kMinWindow) ||
        (!series_.empty() && !Detail::IsCartesian(series_.front().type_))) {
        return false;
    }
    if (first_ != first || end_ != end) {
        first_ = first;
        end_   = end;
        InvalidatePlot();
        if (HasEventSubscriber(kZoomChange)) {
            static_cast<void>(
                EmitEvent(kZoomChange, std::to_string(first) + kSeparator + std::to_string(end)));
        }
    }
    return true;
}

/**
 * @brief Finds the same mark that the corresponding paint pass would display.
 * @param position Location within the target.
 * @return The matching value, or no value if unavailable.
 */
std::optional<ChartItem> Charts::Pick(SkPoint position) {
    const auto bounds = GetBounds();
    EnsurePlot(SkRect::MakeWH(bounds.width(), bounds.height()));
    return plot_ ? plot_->Pick(position) : std::nullopt;
}

/**
 * @brief Set the visible title and refresh its accessible description.
 * @param title Display text.
 */
void Charts::SetTitle(std::string_view title) {
    if (title_ != title) {
        title_ = title;
        InvalidatePlot();
        InvalidateAccessibilityTree();
    }
}

/**
 * @brief Configure the text shown without drawable items.
 * @param text Display text.
 */
void Charts::SetEmptyText(std::string_view text) {
    if (empty_text_ != text) {
        empty_text_ = text;
        InvalidatePlot();
        InvalidateAccessibilityTree();
    }
}

/**
 * @brief Change legend visibility and rebuild the plot layout if necessary.
 * @param enabled Whether the legend is displayed.
 */
void Charts::SetLegendEnabled(bool enabled) noexcept {
    if (legend_ != enabled) {
        legend_ = enabled;
        InvalidatePlot();
    }
}

/**
 * @brief Change only the transient tooltip layer.
 * @param enabled Whether tooltips are displayed.
 */
void Charts::SetTooltipEnabled(bool enabled) noexcept {
    if (tooltip_ != enabled) {
        tooltip_ = enabled;
        Invalidate();
    }
}

/**
 * @brief Enable or disable wheel zoom.
 * @param enabled Whether to consume wheel zoom inside the plot.
 */
void Charts::SetWheelZoomEnabled(bool enabled) noexcept {
    wheel_zoom_ = enabled;
}

/**
 * @brief Apply the column arrangement.
 * @param stacked Whether to stack columns.
 */
void Charts::SetStackedBars(bool stacked) noexcept {
    if (stack_bars_ != stacked) {
        stack_bars_ = stacked;
        InvalidatePlot();
    }
}

/**
 * @brief Replace or restore the plot palette.
 * @param colors Owned colors or an empty vector for the defaults.
 */
void Charts::SetPalette(std::vector<SkColor> colors) {
    if (palette_ != colors) {
        palette_ = std::move(colors);
        InvalidatePlot();
    }
}

/**
 * @brief Assign the callback used after routed item activation.
 * @param handler Callback to retain, or empty to disconnect.
 */
void Charts::SetOnItemActivated(std::function<void(ChartItem)> handler) {
    on_item_activated_ =
        handler ? std::make_shared<const std::function<void(ChartItem)>>(std::move(handler))
                : nullptr;
}

/**
 * @brief Route the legacy event and guard the typed callback against replaced data.
 * @param item Original source index.
 */
void Charts::ActivateItem(ChartItem item) {
    const auto handler  = on_item_activated_;
    const auto revision = data_revision_;
    if (HasEventSubscriber(kActivate) &&
        !EmitEvent(
            kActivate, std::to_string(item.series_) + kSeparator + std::to_string(item.point_))) {
        return;
    }
    if (handler && revision == data_revision_ && IsEnabled()) {
        (*handler)(item);
    }
}

/**
 * @brief Restore the full Cartesian domain.
 */
void Charts::ResetZoom() {
    static_cast<void>(SetXWindow(0, 1));
}

/**
 * @brief Resolves theme colors, title and behavior from view attributes.
 * @param name Attribute name from the layout declaration.
 * @param value New property value.
 * @return True if the property was recognized and accepted.
 */
bool Charts::SetAttribute(std::string_view name, std::string_view value) {
    if (name == kTitle || name == kEmptyText) {
        if (name == kTitle) {
            SetTitle(value);
        } else {
            SetEmptyText(value);
        }
        return true;
    }
    if (name == kLegend || name == kTooltip || name == kWheelZoom || name == kStackBars) {
        const auto enabled = Detail::ParseBoolean(value);
        if (!enabled) {
            return false;
        }
        if (name == kTooltip) {
            SetTooltipEnabled(*enabled);
        } else if (name == kWheelZoom) {
            SetWheelZoomEnabled(*enabled);
        } else if (name == kLegend) {
            SetLegendEnabled(*enabled);
        } else {
            SetStackedBars(*enabled);
        }
        return true;
    }
    if (name == kInk || name == kGrid || name == kTooltipColor) {
        const auto color = Detail::ParseColor(value);
        if (!color) {
            return false;
        }
        if (name == kTooltipColor) {
            tooltip_color_ = *color;
            Invalidate();
        } else {
            (name == kInk ? ink_ : grid_) = *color;
            InvalidatePlot();
        }
        return true;
    }
    if (name == kPalette) {
        std::vector<SkColor> colors;
        while (!value.empty()) {
            const auto pipe  = value.find('|');
            const auto color = Detail::ParseColor(value.substr(0, pipe));
            if (!color) {
                return false;
            }
            colors.push_back(*color);
            if (pipe == std::string_view::npos) {
                break;
            }
            value.remove_prefix(pipe + 1);
            if (value.empty()) {
                return false;
            }
        }
        SetPalette(std::move(colors));
        return true;
    }
    return Element::SetAttribute(name, value);
}

/**
 * @brief Exposes one chart summary to the native accessibility tree.
 * @return Role reported to the native accessibility bridge.
 */
AccessibilityRole Charts::GetAccessibilityRole() const noexcept {
    return AccessibilityRole::LABEL;
}

/**
 * @brief Supplies a textual alternative without enumerating large data series.
 * @param node Node being processed in the hierarchy.
 */
void Charts::DescribeAccessibility(AccessibilityNode& node) const {
    Element::DescribeAccessibility(node);
    node.value_ = !title_.empty() ? title_ : series_.empty() ? empty_text_ : series_.front().name_;
}

/**
 * @brief Drops geometry that changed and requests a repaint.
 */
void Charts::InvalidatePlot() noexcept {
    plot_.reset();
    hovered_.reset();
    pressed_.reset();
    pressed_legend_.reset();
    Invalidate();
}

/**
 * @brief Builds a new cache only for a different logical size or modified chart.
 * @param bounds Rectangle delimiting the operation.
 */
void Charts::EnsurePlot(const SkRect& bounds) {
    if (!bounds.isEmpty() && (!plot_ || !plot_->Matches(bounds))) {
        plot_ = std::make_unique<Detail::ChartPlot>(*this, bounds);
        hovered_.reset();
        pressed_.reset();
        pressed_legend_.reset();
    } else if (bounds.isEmpty() && plot_) {
        plot_.reset();
        hovered_.reset();
        pressed_.reset();
        pressed_legend_.reset();
    }
}

/**
 * @brief Replays static chart contents and the active tooltip.
 * @param canvas Canvas borrowed for the drawing operation.
 * @param bounds Rectangle delimiting the operation.
 */
void Charts::OnDraw(SkCanvas& canvas, const SkRect& bounds) {
    EnsurePlot(bounds);
    if (plot_) {
        plot_->Paint(canvas, *this, IsEnabled() ? hovered_ : std::nullopt, pointer_);
    }
}

/**
 * @brief Handles a primary gesture or one wheel sample in local pixels.
 * @param event Input or control event being dispatched.
 * @return True if the control handled the pointer event.
 */
bool Charts::OnPointer(const PointerEvent& event) {
    if (event.type_ == PointerEvent::Type::CANCEL) {
        const bool consumed = pressed_ || pressed_legend_;
        pressed_.reset();
        pressed_legend_.reset();
        OnPointerLeave();
        return consumed;
    }
    if (!IsEnabled()) {
        return false;
    }
    const SkPoint position{event.x_, event.y_};
    const auto    hit = Pick(position);
    if (!plot_) {
        return false;
    }
    if (event.type_ == PointerEvent::Type::MOVE) {
        if (hit != hovered_ || (tooltip_ && hit && pointer_ != position)) {
            hovered_ = hit;
            pointer_ = position;
            Invalidate();
        }
        return false;
    }
    if (event.type_ == PointerEvent::Type::SCROLL && wheel_zoom_ && !series_.empty() &&
        Detail::IsCartesian(series_.front().type_)) {
        const auto bounds = plot_->GetPlotBounds();
        if (bounds.contains(position.x(), position.y()) && std::isfinite(event.scroll_y_) &&
            event.scroll_y_ != 0) {
            const double fraction = (position.x() - bounds.left()) / bounds.width();
            const double width    = end_ - first_;
            const double length   = std::clamp(
                width * std::exp(std::clamp(-event.scroll_y_ / 240.f, -1.f, 1.f)),
                kMinWindow * 2,
                1.);
            const auto newFirst = std::clamp(first_ + fraction * (width - length), 0., 1. - length);
            if (newFirst != first_ || newFirst + length != end_) {
                return SetXWindow(newFirst, newFirst + length);
            }
        }
        return false;
    }
    const auto legend = plot_->PickLegend(position);
    if (event.type_ == PointerEvent::Type::DOWN) {
        pressed_        = hit;
        pressed_legend_ = legend;
        return hit || legend;
    }
    if (event.type_ == PointerEvent::Type::UP) {
        const auto pressed       = std::exchange(pressed_, {});
        const auto pressedLegend = std::exchange(pressed_legend_, {});
        if (legend && legend == pressedLegend) {
            return SetLegendVisible(*legend, !visible_[*legend]);
        }
        if (hit && hit == pressed) {
            ActivateItem(*hit);
        }
        return pressed || pressedLegend;
    }
    return false;
}

/**
 * @brief Enables local cursor resolution while keeping an arrow in passive regions.
 * @return Default arrow.
 */
CursorKind Charts::GetDefaultCursorKind() const noexcept {
    return CursorKind::ARROW;
}

/**
 * @brief Shows a pointing hand over a clickable geometry region.
 * @param position Element-local pointer position.
 * @param captured Whether this view owns the pointer gesture.
 * @return Chosen cursor.
 */
CursorKind Charts::GetDefaultCursorKindAt(SkPoint position, bool captured) const noexcept {
    if (IsEnabled() && plot_ &&
        (captured || plot_->PickLegend(position) ||
         ((on_item_activated_ || HasEventSubscriber(kActivate)) && plot_->Pick(position)))) {
        return CursorKind::POINTER;
    }
    return CursorKind::ARROW;
}

/**
 * @brief Cancels hover feedback when the pointer leaves.
 */
void Charts::OnPointerLeave() noexcept {
    if (hovered_) {
        hovered_.reset();
        Invalidate();
    }
}

}
