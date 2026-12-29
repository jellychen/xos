/**
 * @file chart-plot.cc
 * @brief Builds Skia charts and shares their geometry with pointer picking.
 */

#include "chart-plot.h"

#include "chart-drawing.h"

#include "charts.h"
#include "../../../../renderer/paint-device-transform.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkPictureRecorder.h"
#include "modules/skparagraph/include/Paragraph.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <numbers>
#include <span>

namespace XOS::UI::Detail {

using namespace ChartDrawing;

namespace {

constexpr auto kItemSeparator = "  ·  ";
constexpr std::array<SkColor, 7>
    kColors{0xFF3679B8, 0xFF118675, 0xFFB86827, 0xFFC64F5E, 0xFF537C72, 0xFF516F8C, 0xFF86752A};
constexpr float        kPointRadius    = 3.f;
constexpr float        kHitRadius      = 7.f;
constexpr float        kAxisHeight     = 20.f;
constexpr double       kDegrees        = 360.0;
constexpr double       kInfinity       = std::numeric_limits<double>::infinity();
constexpr std::size_t  kDenseGeometry  = 4096;
constexpr std::int64_t kMaxLayerPixels = 8 * 1024 * 1024;

/**
 * @brief Expands an empty or zero-width numeric domain to a drawable interval.
 * @param low Low.
 * @param high High.
 */
void ExpandRange(double& low, double& high) {
    if (low == kInfinity) {
        low  = 0;
        high = 1;
    } else if (low == high) {
        const auto margin = std::max(1., std::abs(low) * .05);
        low -= margin;
        high += margin;
    }
}

/**
 * @brief Chooses a human-readable tick spacing.
 * @param extent Extent.
 * @param count Number of entries in the range.
 * @return Interval between adjacent axis ticks.
 */
[[nodiscard]] double TickStep(double extent, int count) {
    const auto target = extent / count;
    const auto unit   = std::pow(10., std::floor(std::log10(target)));
    if (!(unit > 0)) {
        return extent;
    }
    const auto fraction = target / unit;
    return (fraction <= 1 ? 1 : fraction <= 2 ? 2 : fraction <= 5 ? 5 : 10) * unit;
}

}

/**
 * @brief Identifies a non-Cartesian series.
 * @param type Kind of event or operation.
 * @return True when the target is radial.
 */
bool IsRadial(ChartType type) noexcept {
    return type == ChartType::PIE || type == ChartType::DONUT;
}

/**
 * @brief Draws immutable chart commands and builds their local hit index.
 * @param view View involved in this operation.
 * @param bounds Rectangle delimiting the operation.
 */
ChartPlot::ChartPlot(const Charts& view, SkRect bounds)
    : bounds_(bounds), plot_(bounds.makeInset(14, 12)) {
    auto count = view.links_.size();
    for (const auto& series : view.series_) {
        count += series.points_.size();
    }
    dense_ = count >= kDenseGeometry;
    SkPictureRecorder recorder;
    auto&             canvas = *recorder.beginRecording(bounds_);
    canvas.clipRect(bounds_);
    if (!plot_.isEmpty()) {
        DrawHeader(canvas, view);
        if (!view.series_.empty()) {
            const auto type = view.series_.front().type_;
            if (IsCartesian(type)) {
                DrawCartesian(canvas, view);
            } else if (IsRadial(type)) {
                DrawRadial(canvas, view);
            } else if (type == ChartType::RADAR) {
                DrawRadar(canvas, view);
            } else if (type == ChartType::GAUGE) {
                DrawGauge(canvas, view);
            } else {
                DrawNetwork(canvas, view);
            }
        }
        if (radius_ == 0) {
            std::ranges::sort(marks_, {}, [](const Mark& mark) { return mark.bounds_.centerX(); });
        }
        if (marks_.empty() && point_buckets_.empty() && !has_data_ && !plot_.isEmpty()) {
            Text(
                canvas,
                view.empty_text_,
                plot_,
                view.ink_,
                skia::textlayout::TextAlign::kCenter,
                12);
        }
    }
    picture_ = recorder.finishRecordingAsPicture();
}

/**
 * @brief Release the static layer and the last shaped tooltip.
 */
ChartPlot::~ChartPlot() = default;

/**
 * @brief Measures legend captions and only creates hit regions for displayed entries.
 * @param canvas Canvas borrowed for the drawing operation.
 * @param view View involved in this operation.
 */
void ChartPlot::DrawHeader(SkCanvas& canvas, const Charts& view) {
    if (!view.title_.empty()) {
        Text(
            canvas,
            view.title_,
            SkRect::MakeXYWH(plot_.left(), plot_.top(), plot_.width(), 24),
            view.ink_,
            skia::textlayout::TextAlign::kLeft,
            15);
        plot_.fTop += 29;
    }
    if (!view.legend_ ||
        (!view.series_.empty() && view.series_.front().type_ >= ChartType::GAUGE)) {
        return;
    }
    const bool radial = !view.series_.empty() && IsRadial(view.series_.front().type_);
    if (plot_.height() < 84 || view.visible_.empty()) {
        return;
    }
    SkPaint paint;
    paint.setAntiAlias(true);
    const float left = plot_.left();
    auto        x    = left;
    auto        y    = plot_.top();
    for (std::size_t index = 0; index < view.visible_.size(); ++index) {
        const auto& caption =
            radial ? view.series_.front().points_[index].label_ : view.series_[index].name_;
        if (caption.empty()) {
            legend_.emplace_back(SkRect::MakeEmpty());
            continue;
        }
        constexpr float kSwatchAndGap = 16;
        const float     maxWidth      = std::min(142.f, plot_.width() - kSwatchAndGap - 6);
        const auto      ink = view.visible_[index] ? view.ink_ : SkColorSetA(view.ink_, 155);
        const auto label    = Shape(caption, maxWidth, 11, ink, skia::textlayout::TextAlign::kLeft);
        if (!label) {
            break;
        }
        const auto width = kSwatchAndGap + std::min(maxWidth, label->getLongestLine()) + 6;
        if (x + width > plot_.right()) {
            if (y + 22 > plot_.top() + 22 || plot_.bottom() - y < 108) {
                break;
            }
            x = left;
            y += 22;
        }
        legend_.push_back(SkRect::MakeXYWH(x, y, width, 21));
        paint.setColor(view.visible_[index] ? Color(view, index) : view.grid_);
        canvas.drawRoundRect(SkRect::MakeXYWH(x + 1, y + 6, 9, 9), 2, 2, paint);
        label->paint(&canvas, x + kSwatchAndGap, y + (21 - label->getHeight()) / 2);
        x += width + 4;
    }
    if (x != left) {
        plot_.fTop = y + 26;
    }
}

/**
 * @brief Builds linear/categorical scales, draws axes and places all visible marks.
 * @param canvas Canvas borrowed for the drawing operation.
 * @param view View involved in this operation.
 */
void ChartPlot::DrawCartesian(SkCanvas& canvas, const Charts& view) {
    plot_.fLeft += 45;
    plot_.fRight -= 8;
    plot_.fBottom -= kAxisHeight;
    if (plot_.isEmpty() || view.series_.empty()) {
        return;
    }
    const bool categorical = !view.categories_.empty();
    const auto accepted    = [&](const ChartPoint& point) {
        return std::isfinite(point.y_) &&
               (!categorical || (point.x_ >= 0 && point.x_ < view.categories_.size() &&
                                 std::trunc(point.x_) == point.x_));
    };
    double      loX = kInfinity, hiX = -kInfinity, loY = kInfinity, hiY = -kInfinity;
    std::size_t bars = 0;
    std::map<double, std::array<double, 2>> barValues;
    for (std::size_t index = 0; index < view.series_.size(); ++index) {
        if (!view.visible_[index]) {
            continue;
        }
        const auto& series = view.series_[index];
        const bool  bar    = series.type_ == ChartType::BAR;
        bars += bar;
        for (const auto& point : series.points_) {
            if (!accepted(point)) {
                continue;
            }
            loX = std::min(loX, point.x_);
            hiX = std::max(hiX, point.x_);
            loY = std::min(loY, point.y_);
            hiY = std::max(hiY, point.y_);
            if (bar && (view.stack_bars_ || !categorical)) {
                auto& stack = barValues[point.x_];
                if (view.stack_bars_) {
                    stack[point.y_ < 0] += point.y_;
                }
            }
        }
        if (bar || series.type_ == ChartType::AREA) {
            loY = std::min(loY, 0.);
            hiY = std::max(hiY, 0.);
        }
    }
    if (view.stack_bars_) {
        for (auto& [coordinate, stack] : barValues) {
            loY   = std::min(loY, stack[1]);
            hiY   = std::max(hiY, stack[0]);
            stack = {};
        }
    }
    double barStep = 1;
    if (barValues.size() > 1 && !categorical) {
        barStep = kInfinity;
        for (auto point = std::next(barValues.begin()); point != barValues.end(); ++point) {
            barStep = std::min(barStep, point->first - std::prev(point)->first);
        }
    }
    if (categorical) {
        loX = -.5;
        hiX = static_cast<double>(view.categories_.size()) - .5;
    } else if (bars && loX != kInfinity) {
        const auto pad = barValues.size() == 1 ? std::max(.5, std::abs(loX) * .025) : barStep * .5;
        loX -= pad;
        hiX += pad;
        if (barValues.size() == 1) {
            barStep = pad * 2;
        }
    }
    ExpandRange(loX, hiX);
    ExpandRange(loY, hiY);
    const auto domainLo = loX;
    const auto domain   = hiX - loX;
    loX                 = domainLo + domain * view.first_;
    hiX                 = domainLo + domain * view.end_;
    if (!(hiX > loX)) {
        return;
    }
    const auto roundStep = TickStep(hiY - loY, 4);
    loY                  = std::floor(loY / roundStep) * roundStep;
    hiY                  = std::ceil(hiY / roundStep) * roundStep;
    ExpandRange(loY, hiY);
    const auto toX = [&](double value) {
        return plot_.left() + plot_.width() * static_cast<float>(std::clamp(
                                                  (value - loX) / (hiX - loX), -128., 129.));
    };
    const auto toY = [&](double value) {
        return plot_.bottom() - plot_.height() * static_cast<float>((value - loY) / (hiY - loY));
    };

    SkPaint paint;
    paint.setColor(view.grid_);
    paint.setStrokeWidth(0);
    for (int tick = 0; tick < 9; ++tick) {
        const double value = loY + roundStep * tick;
        if (value > hiY + roundStep * .001) {
            break;
        }
        const auto y = toY(value);
        canvas.drawLine(plot_.left(), y, plot_.right(), y, paint);
        Text(
            canvas,
            Number(value),
            SkRect::MakeLTRB(bounds_.left() + 2, y - 10, plot_.left() - 7, y + 10),
            view.ink_,
            skia::textlayout::TextAlign::kRight);
    }
    const int    labels = std::max(2, static_cast<int>(std::min(10.f, plot_.width() / 68)));
    const double step =
        categorical ? std::max(1., std::ceil((hiX - loX) / labels)) : TickStep(hiX - loX, labels);
    const double start     = std::ceil(loX / step) * step;
    const float  textWidth = (plot_.width() / labels) - 4;
    for (int tick = 0; tick <= labels + 2; ++tick) {
        const double value = start + step * tick;
        if (value > hiX || (categorical && value >= view.categories_.size())) {
            break;
        }
        if (categorical && value < 0) {
            continue;
        }
        const float x =
            std::clamp(toX(value) - textWidth / 2, bounds_.left(), bounds_.right() - textWidth);
        Text(
            canvas,
            categorical ? view.categories_[static_cast<std::size_t>(value)] : Number(value),
            SkRect::MakeXYWH(x, plot_.bottom() + 4, textWidth, 17),
            view.ink_,
            skia::textlayout::TextAlign::kCenter);
    }

    SkAutoCanvasRestore clip(&canvas, true);
    canvas.clipRect(plot_);
    const float group = std::clamp(
        static_cast<float>(static_cast<double>(plot_.width()) * barStep / (hiX - loX) * .72),
        1.f,
        88.f);
    const float barWidth       = group / std::max<std::size_t>(1, view.stack_bars_ ? 1 : bars);
    std::size_t barIndex       = 0;
    const auto  containsSample = [&](float x, float y) {
        /*
         * The Skia clip preserves the visible half of symbols centered on an axis edge.
         */
        return x >= plot_.left() && x <= plot_.right() && y >= plot_.top() && y <= plot_.bottom();
    };
    for (std::size_t index = 0; index < view.series_.size(); ++index) {
        if (!view.visible_[index]) {
            continue;
        }
        const auto& series  = view.series_[index];
        const bool  bar     = series.type_ == ChartType::BAR;
        const bool  area    = series.type_ == ChartType::AREA;
        const bool  scatter = series.type_ == ChartType::SCATTER;
        auto        first   = series.points_.begin();
        auto        end     = series.points_.end();
        if (!scatter) {
            first = std::ranges::lower_bound(series.points_, loX, {}, &ChartPoint::x_);
            end   = std::ranges::upper_bound(series.points_, hiX, {}, &ChartPoint::x_);

            /*
             * Retain adjacent samples so line segments cross the edges of a zoomed plot.
             */
            if (first != series.points_.begin()) {
                --first;
            }
            if (end != series.points_.end()) {
                ++end;
            }
        }
        const auto           color = Color(view, index);
        SkPathBuilder        line, fill;
        std::vector<SkPoint> dots;
        SkPoint              previous{};
        bool                 connected = false;
        const float          zero      = std::clamp(toY(0), plot_.top(), plot_.bottom());
        const auto           closeArea = [&] {
            if (area && connected) {
                fill.lineTo(previous.x(), zero).close();
            }
        };
        paint.setAntiAlias(true);
        paint.setColor(color);
        paint.setStyle(SkPaint::kFill_Style);
        for (auto point = first; point != end; ++point) {
            if (!accepted(*point)) {
                closeArea();
                connected = false;
                continue;
            }
            const ChartItem item{index, static_cast<std::size_t>(point - series.points_.begin())};
            const auto      x = toX(point->x_);
            const auto      y = toY(point->y_);
            if (bar) {
                if (x + group <= plot_.left() || x - group >= plot_.right()) {
                    continue;
                }
                double base = 0;
                if (view.stack_bars_) {
                    auto& stack = barValues.at(point->x_)[point->y_ < 0];
                    base        = stack;
                    stack += point->y_;
                }
                const float lo   = toY(base);
                const float hi   = toY(base + point->y_);
                const auto  left = x - group / 2 + (view.stack_bars_ ? 0 : barWidth * barIndex);
                const auto  mark = SkRect::MakeLTRB(
                    left, std::min(lo, hi), left + barWidth * .94f, std::max(lo, hi));
                canvas.drawRect(mark, paint);
                RecordMark(item, mark.height() == 0 ? mark.makeOutset(0, 2) : mark);
            } else if (scatter) {
                if (containsSample(x, y)) {
                    dots.push_back({x, y});
                    RecordMark(
                        item,
                        SkRect::MakeXYWH(
                            x - kHitRadius, y - kHitRadius, 2 * kHitRadius, 2 * kHitRadius),
                        true);
                }
            } else {
                if (connected) {
                    line.lineTo(x, y);
                    has_data_ |= previous.x() <= plot_.right() && x >= plot_.left();
                    if (area) {
                        fill.lineTo(x, y);
                    }
                } else {
                    line.moveTo(x, y);
                    if (area) {
                        fill.moveTo(x, zero).lineTo(x, y);
                    }
                }
                connected = true;
                previous  = {x, y};
                if (containsSample(x, y)) {
                    RecordMark(
                        item,
                        SkRect::MakeXYWH(
                            x - kHitRadius, y - kHitRadius, 2 * kHitRadius, 2 * kHitRadius),
                        true);
                    if (series.points_.size() <= 24) {
                        dots.push_back(previous);
                    }
                }
            }
        }
        closeArea();
        if (area) {
            paint.setColor(SkColorSetA(color, SkColorGetA(color) / 4));
            canvas.drawPath(fill.detach(), paint);
        }
        if (!bar && !scatter) {
            paint.setColor(color);
            paint.setStyle(SkPaint::kStroke_Style);
            paint.setStrokeWidth(2);
            paint.setStrokeJoin(SkPaint::kRound_Join);
            canvas.drawPath(line.detach(), paint);
        }
        if (!dots.empty()) {
            paint.setColor(color);
            paint.setStrokeCap(SkPaint::kRound_Cap);
            paint.setStrokeWidth(kPointRadius * 2);
            canvas.drawPoints(SkCanvas::kPoints_PointMode, {dots.data(), dots.size()}, paint);
        }
        barIndex += bar;
    }
}

/**
 * @brief Builds angular spans and renders pie or donut sectors.
 * @param canvas Canvas borrowed for the drawing operation.
 * @param view View involved in this operation.
 */
void ChartPlot::DrawRadial(SkCanvas& canvas, const Charts& view) {
    if (plot_.isEmpty()) {
        return;
    }
    const auto& series = view.series_.front();
    double      total  = 0;
    for (std::size_t index = 0; index < series.points_.size(); ++index) {
        if (view.visible_[index] && std::isfinite(series.points_[index].y_)) {
            total += series.points_[index].y_;
        }
    }
    if (!(total > 0)) {
        return;
    }
    radius_ = std::min(plot_.width(), plot_.height()) * .43f;
    hole_   = series.type_ == ChartType::DONUT ? radius_ * .61f : 0.f;
    const SkPoint center{plot_.centerX(), plot_.centerY()};
    double        used = 0;
    SkPaint       paint;
    paint.setAntiAlias(true);
    for (std::size_t index = 0; index < series.points_.size(); ++index) {
        const auto value = series.points_[index].y_;
        if (!view.visible_[index] || !(value > 0)) {
            continue;
        }
        const auto start = used / total * kDegrees;
        used += value;
        const auto end = used / total * kDegrees;
        if (start < end) {
            paint.setColor(Color(view, index));
            Sector(canvas, center, radius_, hole_, start, end, paint);
            marks_.push_back({
                {0, index},
                {},
                start, end
            });
        }
    }
    if (hole_ >= 24) {
        Text(
            canvas,
            Number(total),
            SkRect::MakeXYWH(center.x() - hole_, center.y() - 16, 2 * hole_, 32),
            view.ink_,
            skia::textlayout::TextAlign::kCenter,
            17);
    }
}

/**
 * @brief Applies an explicit series color or a themed palette index.
 * @param view View involved in this operation.
 * @param index Zero-based position in the collection.
 * @return Color selected for drawing.
 */
SkColor ChartPlot::Color(const Charts& view, std::size_t index) noexcept {
    const bool radial = !view.series_.empty() && IsRadial(view.series_.front().type_);
    if (!radial && index < view.series_.size() && view.series_[index].color_) {
        return *view.series_[index].color_;
    }
    const auto palette = view.palette_.empty() ? std::span<const SkColor>(kColors)
                                               : std::span<const SkColor>(view.palette_);
    return palette[index % palette.size()];
}

/**
 * @brief Clip and index mark geometry for pointer queries.
 * @param item Source item.
 * @param bounds Mark bounds before clipping.
 * @param small True for a point mark.
 */
void ChartPlot::RecordMark(ChartItem item, SkRect bounds, bool small) {
    if (!bounds.intersect(plot_)) {
        return;
    }
    if (!small) {
        hit_width_ = std::max(hit_width_, bounds.width() / 2);
        marks_.push_back({item, bounds});
        return;
    }
    if (point_buckets_.empty()) {
        const auto size = [](float pixels) {
            return static_cast<int>(std::clamp(std::ceil(pixels / (2 * kHitRadius)), 1.f, 64.f));
        };
        point_grid_ = SkISize::Make(size(plot_.width()), size(plot_.height()));
        point_buckets_.resize(point_grid_.width() * point_grid_.height());
    }
    const auto cell   = PointCell(bounds.center());
    auto&      bucket = point_buckets_[cell.y() * point_grid_.width() + cell.x()];
    if (!bucket.empty() && bucket.back().bounds_ == bounds) {
        /*
         * Coincident points share a hit area. The most recently drawn is the topmost item.
         */
        bucket.back().item_ = item;
    } else {
        bucket.push_back({item, bounds});
    }
}

/**
 * @brief Map a position into the bounded screen-space point grid.
 * @param point Position in logical pixels.
 * @return Grid column and row.
 */
SkIPoint ChartPlot::PointCell(SkPoint point) const noexcept {
    const auto cell = [](float coordinate, float origin, float length, int count) {
        const auto fraction = std::clamp((coordinate - origin) / length, 0.f, 1.f);
        return std::min(count - 1, static_cast<int>(fraction * count));
    };
    return {
        cell(point.x(), plot_.left(), plot_.width(), point_grid_.width()),
        cell(point.y(), plot_.top(), plot_.height(), point_grid_.height())};
}

/**
 * @brief Resolves the original item at a point using the current plot's geometry.
 * @param point Position to test in the target coordinate space.
 * @return The matching value, or no value if unavailable.
 */
std::optional<ChartItem> ChartPlot::Pick(SkPoint point) const noexcept {
    if (!plot_.contains(point.x(), point.y())) {
        return {};
    }
    if (radius_ > 0) {
        const auto dx = point.x() - plot_.centerX(), dy = point.y() - plot_.centerY();
        const auto distance = std::hypot(dx, dy);
        if (distance > radius_ || distance < hole_) {
            return {};
        }
        double angle    = std::atan2(dx, -dy) * 180. / std::numbers::pi;
        angle           = angle < 0 ? angle + kDegrees : angle;
        const auto mark = std::ranges::upper_bound(marks_, angle, {}, &Mark::end_);
        return mark != marks_.end() && angle >= mark->start_ ? std::optional(mark->item_)
                                                             : std::nullopt;
    }
    auto mark = std::ranges::lower_bound(marks_, point.x() - hit_width_, {}, [](const Mark& entry) {
        return entry.bounds_.centerX();
    });
    std::optional<ChartItem> hit;
    float                    nearest  = std::numeric_limits<float>::infinity();
    const auto               consider = [&](const Mark& candidate) {
        if (!candidate.bounds_.contains(point.x(), point.y())) {
            return;
        }
        const float dx       = point.x() - candidate.bounds_.centerX();
        const float dy       = point.y() - candidate.bounds_.centerY();
        const float distance = dx * dx + dy * dy;
        if (distance < nearest || (distance == nearest && hit &&
                                   std::pair(candidate.item_.series_, candidate.item_.point_) >
                                       std::pair(hit->series_, hit->point_))) {
            nearest = distance;
            hit     = candidate.item_;
        }
    };
    for (; mark != marks_.end() && mark->bounds_.centerX() <= point.x() + hit_width_; ++mark) {
        consider(*mark);
    }
    if (!point_buckets_.empty()) {
        const auto first = PointCell({point.x() - kHitRadius, point.y() - kHitRadius});
        const auto last  = PointCell({point.x() + kHitRadius, point.y() + kHitRadius});
        for (int y = first.y(); y <= last.y(); ++y) {
            for (int x = first.x(); x <= last.x(); ++x) {
                for (const auto& candidate : point_buckets_[y * point_grid_.width() + x]) {
                    consider(candidate);
                }
            }
        }
    }
    return hit;
}

/**
 * @brief Returns the legend entry with a drawn row under the pointer.
 * @param point Position to test in the target coordinate space.
 * @return The matching position, or no value if unavailable.
 */
std::optional<std::size_t> ChartPlot::PickLegend(SkPoint point) const noexcept {
    const auto item = std::ranges::find_if(
        legend_, [&](SkRect bounds) { return bounds.contains(point.x(), point.y()); });
    return item != legend_.end() ? std::optional<std::size_t>(item - legend_.begin())
                                 : std::nullopt;
}

/**
 * @brief Cache dense chart pixels on the current drawing device when within budget.
 * @param canvas Destination canvas.
 */
void ChartPlot::PaintBase(SkCanvas& canvas) const {
    if (dense_) {
        const auto metrics = CanvasMetrics::Resolve(
            SkSize::Make(bounds_.width(), bounds_.height()), PaintDeviceTransform::Get(canvas));
        const auto pixels = static_cast<std::int64_t>(metrics.physical_size_.width()) *
                            metrics.physical_size_.height();
        if (pixels > 0 && pixels <= kMaxLayerPixels) {
            const auto status = static_layer_.Prepare(canvas, bounds_);
            if (status == CanvasLayer::Status::CREATED) {
                auto&               layer = static_layer_.BeginUpdate();
                const auto          ratio = static_layer_.GetMetrics().pixel_ratio_;
                SkAutoCanvasRestore restore(&layer, true);
                layer.clear(SK_ColorTRANSPARENT);
                layer.scale(ratio.width(), ratio.height());
                layer.translate(-bounds_.left(), -bounds_.top());
                layer.drawPicture(picture_);
            }
            if (status != CanvasLayer::Status::UNAVAILABLE) {
                static_layer_.Paint(canvas, bounds_);
                return;
            }
        } else {
            static_layer_.Reset();
        }
    }
    canvas.drawPicture(picture_);
}

/**
 * @brief Replays base commands and paints a clamped tooltip when something is hovered.
 * @param canvas Canvas borrowed for the drawing operation.
 * @param view View involved in this operation.
 * @param item Item.
 * @param pointer Whether focus was requested by a pointer.
 */
void ChartPlot::Paint(
    SkCanvas&                       canvas,
    const Charts&                   view,
    const std::optional<ChartItem>& item,
    SkPoint                         pointer) const {
    PaintBase(canvas);
    if (!view.tooltip_ || !item) {
        return;
    }
    const float available = std::min(240.f, bounds_.width() - 16);
    if (tooltip_item_ != item) {
        const auto& series = view.series_[item->series_];
        const auto& point  = series.points_[item->point_];
        std::string label  = point.label_;
        if (label.empty() && (IsCartesian(series.type_) || series.type_ == ChartType::RADAR) &&
            !view.categories_.empty() && point.x_ >= 0 && point.x_ < view.categories_.size()) {
            label = view.categories_[static_cast<std::size_t>(point.x_)];
        }
        if (label.empty()) {
            label = series.name_;
        }
        if (!label.empty()) {
            label += kItemSeparator;
        }
        label += Number(point.y_);
        tooltip_text_ =
            Shape(label, available - 20, 12, view.ink_, skia::textlayout::TextAlign::kLeft);
        tooltip_item_ = item;
    }
    auto* text = tooltip_text_.get();
    if (!text || bounds_.height() < 36) {
        return;
    }
    const float width = std::min(available, text->getLongestLine() + 20);
    const float x = std::clamp(pointer.x() + 12, bounds_.left() + 4, bounds_.right() - width - 4);
    const float y = pointer.y() + 41 < bounds_.bottom()
                        ? pointer.y() + 11
                        : std::max(bounds_.top() + 4, pointer.y() - 35);
    const auto  rect = SkRect::MakeXYWH(x, y, width, 29);
    SkPaint     panel;
    panel.setAntiAlias(true);
    panel.setColor(view.tooltip_color_);
    canvas.drawRoundRect(rect, 6, 6, panel);
    panel.setColor(view.grid_);
    panel.setStyle(SkPaint::kStroke_Style);
    panel.setStrokeWidth(1);
    canvas.drawRoundRect(rect, 6, 6, panel);
    text->paint(&canvas, x + 10, rect.centerY() - text->getHeight() / 2);
}

/**
 * @brief Returns the chart's current local data rectangle.
 * @return The current plot bounds.
 */
SkRect ChartPlot::GetPlotBounds() const noexcept {
    return plot_;
}

/**
 * @brief Reuses the current local recording when the logical viewport is unchanged.
 * @param bounds Rectangle delimiting the operation.
 * @return True when the input matches the shortcut.
 */
bool ChartPlot::Matches(SkRect bounds) const noexcept {
    return bounds_ == bounds;
}

}
