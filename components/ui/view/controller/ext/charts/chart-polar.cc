/**
 * @file chart-polar.cc
 * @brief Records radar profiles and angular gauges.
 */

#include "chart-plot.h"

#include "chart-drawing.h"
#include "charts.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPathBuilder.h"

#include <algorithm>
#include <cmath>

namespace XOS::UI::Detail {

using namespace ChartDrawing;

namespace {

constexpr double kTurn       = 360;
constexpr double kGaugeStart = 225;
constexpr double kGaugeSweep = 270;

}

/**
 * @brief Place axis labels around a regular polygon and draw each visible profile.
 * @param canvas Borrowed chart canvas.
 * @param view Validated radar series.
 */
void ChartPlot::DrawRadar(SkCanvas& canvas, const Charts& view) {
    const auto axes = view.categories_.size();
    if (axes < 3 || plot_.width() < 110 || plot_.height() < 80) {
        return;
    }
    const SkPoint center{plot_.centerX(), plot_.centerY()};
    const float   radius = std::min((plot_.width() - 92) / 2, (plot_.height() - 40) / 2);
    const double  angle  = kTurn / static_cast<double>(axes);
    double        scale  = 0;
    for (std::size_t i = 0; i < view.series_.size(); ++i) {
        if (view.visible_[i]) {
            for (const auto& point : view.series_[i].points_) {
                scale = std::max(scale, point.y_);
            }
        }
    }
    if (scale == 0) {
        scale = 1;
    }
    SkPaint paint;
    paint.setAntiAlias(true);
    paint.setColor(view.grid_);
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeWidth(1);
    for (unsigned ring = 1; ring <= 4; ++ring) {
        SkPathBuilder path;
        path.moveTo(Around(center, radius * ring / 4, 0));
        for (std::size_t i = 1; i < axes; ++i) {
            path.lineTo(Around(center, radius * ring / 4, i * angle));
        }
        canvas.drawPath(path.close().detach(), paint);
    }
    const auto count       = static_cast<std::size_t>(std::max(3.f, radius / 8));
    const auto labelStride = std::max<std::size_t>(1, (axes + count - 1) / count);
    for (std::size_t i = 0; i < axes; ++i) {
        const auto tip = Around(center, radius, i * angle);
        canvas.drawLine(center.x(), center.y(), tip.x(), tip.y(), paint);
        if (i % labelStride == 0) {
            const auto  label = Around(center, radius + 11.f, i * angle);
            const float left  = std::clamp(label.x() - 34, plot_.left(), plot_.right() - 68);
            Text(
                canvas,
                view.categories_[i],
                SkRect::MakeXYWH(left, label.y() - 8, 68, 16),
                view.ink_,
                skia::textlayout::TextAlign::kCenter);
        }
    }
    for (std::size_t index = 0; index < view.series_.size(); ++index) {
        if (!view.visible_[index] || view.series_[index].points_.size() != axes) {
            continue;
        }
        const auto    color = Color(view, index);
        SkPathBuilder path;
        for (std::size_t i = 0; i < axes; ++i) {
            const auto ratio    = std::clamp(view.series_[index].points_[i].y_ / scale, 0., 1.);
            const auto position = Around(center, radius * static_cast<float>(ratio), angle * i);
            if (i == 0) {
                path.moveTo(position);
            } else {
                path.lineTo(position);
            }
            RecordMark(
                {index, i}, SkRect::MakeXYWH(position.x() - 6, position.y() - 6, 12, 12), true);
        }
        const auto outline = path.close().detach();
        paint.setStyle(SkPaint::kFill_Style);
        paint.setColor(SkColorSetA(color, SkColorGetA(color) / 4));
        canvas.drawPath(outline, paint);
        paint.setStyle(SkPaint::kStroke_Style);
        paint.setColor(color);
        paint.setStrokeWidth(2);
        canvas.drawPath(outline, paint);
    }
}

/**
 * @brief Render an angular reading with a guide track and endpoint labels.
 * @param canvas Borrowed chart canvas.
 * @param view Validated gauge reading and limits.
 */
void ChartPlot::DrawGauge(SkCanvas& canvas, const Charts& view) {
    if (view.series_.front().points_.empty() || !view.visible_.front() || plot_.isEmpty()) {
        return;
    }
    const float radius = std::min(plot_.width(), plot_.height()) * .38f;
    if (radius < 16) {
        return;
    }
    const SkPoint center{plot_.centerX(), plot_.centerY()};
    const auto&   point = view.series_.front().points_.front();
    const auto    ratio =
        (point.y_ - view.gauge_minimum_) / (view.gauge_maximum_ - view.gauge_minimum_);
    const auto track =
        SkRect::MakeXYWH(center.x() - radius, center.y() - radius, 2 * radius, 2 * radius);
    SkPaint paint;
    paint.setAntiAlias(true);
    paint.setStrokeWidth(std::clamp(radius / 7, 5.f, 16.f));
    paint.setStrokeCap(SkPaint::kRound_Cap);
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setColor(view.grid_);
    canvas.drawArc(track, kGaugeStart - 90, kGaugeSweep, false, paint);
    if (ratio > 0) {
        paint.setColor(Color(view, 0));
        canvas.drawArc(
            track, kGaugeStart - 90, static_cast<float>(ratio * kGaugeSweep), false, paint);
    }
    const auto reading =
        SkRect::MakeXYWH(center.x() - radius * .72f, center.y() - 18, radius * 1.44f, 30);
    Text(canvas, Number(point.y_), reading, view.ink_, skia::textlayout::TextAlign::kCenter, 22);
    Text(
        canvas,
        point.label_,
        reading.makeOffset(0, 23),
        view.ink_,
        skia::textlayout::TextAlign::kCenter);
    for (const bool maximum : {false, true}) {
        const auto edge = Around(center, radius, kGaugeStart + (maximum ? kGaugeSweep : 0));
        Text(
            canvas,
            Number(maximum ? view.gauge_maximum_ : view.gauge_minimum_),
            SkRect::MakeXYWH(edge.x() - 26, edge.y() + 8, 52, 16),
            view.ink_,
            skia::textlayout::TextAlign::kCenter);
    }
    RecordMark({0, 0}, reading);
}

}
