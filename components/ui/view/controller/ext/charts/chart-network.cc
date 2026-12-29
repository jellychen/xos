/**
 * @file chart-network.cc
 * @brief Lays out networks, hierarchies and weighted flows in logical coordinates.
 */

#include "chart-plot.h"

#include "chart-drawing.h"
#include "charts.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPathBuilder.h"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace XOS::UI::Detail {

using namespace ChartDrawing;

namespace {

constexpr double kCircle = 360.0;

/**
 * @brief Build depth columns in one traversal of a validated acyclic graph.
 * @param links Links grouped by source node.
 * @param offsets Outgoing range starts with a final sentinel.
 * @param order Nodes in deterministic topological order.
 * @return Node indices in each depth column.
 */
std::vector<std::vector<std::size_t>> Layers(
    std::span<const ChartLink>   links,
    std::span<const std::size_t> offsets,
    std::span<const std::size_t> order) {
    std::vector<std::size_t>              depths(order.size());
    std::vector<std::vector<std::size_t>> groups;
    for (auto node : order) {
        const auto depth = depths[node];
        if (depth >= groups.size()) {
            groups.resize(depth + 1);
        }
        groups[depth].push_back(node);
        for (auto edge = offsets[node]; edge < offsets[node + 1]; ++edge) {
            const auto child = links[edge].target_;
            depths[child]    = std::max(depths[child], depth + 1);
        }
    }
    return groups;
}

/**
 * @brief Draw a cubic connector between horizontally separated nodes.
 * @param canvas Borrowed destination.
 * @param from Start position.
 * @param to End position.
 * @param paint Stroke paint.
 */
void Connect(SkCanvas& canvas, SkPoint from, SkPoint to, const SkPaint& paint) {
    const float   mid = (from.x() + to.x()) * .5f;
    SkPathBuilder path;
    path.moveTo(from).cubicTo(mid, from.y(), mid, to.y(), to.x(), to.y());
    canvas.drawPath(path.detach(), paint);
}

}

/**
 * @brief Dispatch the requested network projection.
 * @param canvas Borrowed chart canvas.
 * @param view Validated topology and source points.
 */
void ChartPlot::DrawNetwork(SkCanvas& canvas, const Charts& view) {
    if (view.series_.front().points_.empty() || !view.visible_.front() || plot_.isEmpty()) {
        return;
    }
    SkAutoCanvasRestore clip(&canvas, true);
    canvas.clipRect(plot_);
    switch (view.series_.front().type_) {
    case ChartType::TREE:    DrawTree(canvas, view); break;
    case ChartType::TREEMAP: DrawTreemap(canvas, view); break;
    case ChartType::GRAPH:   DrawGraph(canvas, view); break;
    case ChartType::CHORD:   DrawChord(canvas, view); break;
    case ChartType::SANKEY:  DrawSankey(canvas, view); break;
    default:                 break;
    }
}

/**
 * @brief Draw a hierarchical tree in depth columns without recursive traversal.
 * @param canvas Borrowed chart canvas.
 * @param view Validated hierarchy.
 */
void ChartPlot::DrawTree(SkCanvas& canvas, const Charts& view) {
    const auto&          points  = view.series_.front().points_;
    const auto           columns = Layers(view.links_, view.link_offsets_, view.topological_);
    std::vector<SkPoint> positions(points.size());
    const float          spacing    = plot_.width() / columns.size();
    const float          labelWidth = std::min(spacing - 13, 112.f);
    for (std::size_t depth = 0; depth < columns.size(); ++depth) {
        const auto& nodes = columns[depth];
        const float row   = plot_.height() / nodes.size();
        for (std::size_t i = 0; i < nodes.size(); ++i) {
            positions[nodes[i]] = {
                plot_.left() + depth * spacing + 7, plot_.top() + (i + .5f) * row};
        }
    }
    SkPaint paint;
    paint.setAntiAlias(true);
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeWidth(1);
    paint.setColor(view.grid_);
    for (const auto& link : view.links_) {
        const auto from = positions[link.source_];
        const auto to   = positions[link.target_];
        Connect(canvas, {from.x() + (labelWidth >= 18 ? labelWidth + 9 : 0), from.y()}, to, paint);
    }
    paint.setStyle(SkPaint::kFill_Style);
    for (std::size_t depth = 0; depth < columns.size(); ++depth) {
        const auto& nodes  = columns[depth];
        const bool  labels = labelWidth >= 18 && plot_.height() / nodes.size() >= 15;
        for (std::size_t index : nodes) {
            const auto point = positions[index];
            paint.setColor(Color(view, depth));
            canvas.drawCircle(point.x(), point.y(), std::clamp(spacing * .1f, 1.f, 3.f), paint);
            auto hit = SkRect::MakeXYWH(point.x() - 5, point.y() - 5, 10, 10);
            if (labels) {
                const auto label = SkRect::MakeXYWH(point.x() + 9, point.y() - 8, labelWidth, 16);
                Text(canvas, points[index].label_, label, view.ink_);
                hit.join(label);
            }
            RecordMark({0, index}, hit, !labels);
        }
    }
}

/**
 * @brief Split sibling regions by aggregate leaf weight and draw visible rectangles.
 * @param canvas Borrowed chart canvas.
 * @param view Validated weighted hierarchy.
 */
void ChartPlot::DrawTreemap(SkCanvas& canvas, const Charts& view) {
    const auto&         points = view.series_.front().points_;
    std::vector<double> weights(points.size());
    std::vector<bool>   child(points.size());
    for (const auto& link : view.links_) {
        child[link.target_] = true;
    }
    for (auto node = view.topological_.rbegin(); node != view.topological_.rend(); ++node) {
        const auto first = view.link_offsets_[*node], end = view.link_offsets_[*node + 1];
        if (first == end) {
            weights[*node] = points[*node].y_;
        } else {
            for (auto edge = first; edge < end; ++edge) {
                weights[*node] += weights[view.links_[edge].target_];
            }
        }
    }
    double total = 0;
    for (std::size_t node = 0; node < points.size(); ++node) {
        if (!child[node]) {
            total += weights[node];
        }
    }
    std::vector<SkRect> slots(points.size(), SkRect::MakeEmpty());
    const auto          split = [](SkRect& room, double fraction, bool horizontal) {
        SkRect slot = room;
        if (horizontal) {
            slot.fRight = room.left() + room.width() * static_cast<float>(fraction);
            room.fLeft  = slot.right();
        } else {
            slot.fBottom = room.top() + room.height() * static_cast<float>(fraction);
            room.fTop    = slot.bottom();
        }
        return slot;
    };
    const auto fraction = [](double weight, double amount) {
        return amount > 0 ? std::clamp(weight / amount, 0., 1.) : 0.;
    };
    auto       rootSpace  = plot_;
    const bool horizontal = plot_.width() >= plot_.height();
    for (auto node : view.topological_) {
        if (!child[node]) {
            slots[node] = split(rootSpace, fraction(weights[node], total), horizontal);
            total -= weights[node];
        }
    }
    SkPaint paint;
    paint.setAntiAlias(true);
    for (auto node : view.topological_) {
        const auto slot = slots[node].makeInset(.75f, .75f);
        if (slot.isEmpty()) {
            continue;
        }
        const auto first = view.link_offsets_[node], end = view.link_offsets_[node + 1];
        const bool branch = first != end;
        const auto color  = Color(view, node);
        paint.setColor(branch ? SkColorSetA(color, 38) : SkColorSetA(color, 78));
        canvas.drawRoundRect(slot, 2, 2, paint);
        const bool labeled = slot.width() >= 24 && slot.height() >= 17;
        if (labeled) {
            Text(
                canvas,
                points[node].label_,
                SkRect::MakeXYWH(slot.left() + 5, slot.top(), slot.width() - 10, 17),
                view.ink_);
        }
        if (!branch || slot.width() < 5 || slot.height() < 5) {
            RecordMark({0, node}, slot);
            continue;
        }
        auto room = slot.makeInset(2, 2);
        if (labeled && room.height() >= 32) {
            room.fTop += 16;
        }
        if (room.isEmpty()) {
            RecordMark({0, node}, slot);
            continue;
        }
        const bool alongX    = room.width() >= room.height();
        double     available = weights[node];
        for (auto edge = first; edge < end; ++edge) {
            const auto index = view.links_[edge].target_;
            slots[index]     = split(room, fraction(weights[index], available), alongX);
            available -= weights[index];
        }
    }
}

/**
 * @brief Draw both directed and cyclic relationships on a stable circular layout.
 * @param canvas Borrowed chart canvas.
 * @param view Validated graph.
 */
void ChartPlot::DrawGraph(SkCanvas& canvas, const Charts& view) {
    const auto&   points = view.series_.front().points_;
    const bool    labels = points.size() <= 22 && plot_.width() >= 160 && plot_.height() >= 100;
    const auto    radius = std::min(plot_.width(), plot_.height()) * (labels ? .34f : .43f);
    const SkPoint center{plot_.centerX(), plot_.centerY()};
    std::vector<SkPoint> positions(points.size());
    for (std::size_t i = 0; i < points.size(); ++i) {
        positions[i] =
            points.size() == 1 ? center : Around(center, radius, i * kCircle / points.size());
    }
    SkPaint paint;
    paint.setAntiAlias(true);
    paint.setStyle(SkPaint::kStroke_Style);
    for (const auto& link : view.links_) {
        paint.setColor(SkColorSetA(Color(view, link.source_), 120));
        paint.setStrokeWidth(static_cast<float>(std::clamp(std::sqrt(link.value_), 1., 5.)));
        const auto from = positions[link.source_], to = positions[link.target_];
        if (link.source_ == link.target_) {
            canvas.drawCircle(from.x() + 7, from.y() - 7, 8, paint);
        } else {
            SkPathBuilder path;
            const SkPoint control{
                (from.x() + to.x() + center.x()) / 3, (from.y() + to.y() + center.y()) / 3};
            path.moveTo(from).quadTo(control, to);
            canvas.drawPath(path.detach(), paint);
        }
    }
    paint.setStyle(SkPaint::kFill_Style);
    const float dot =
        std::clamp(radius * .3f / std::sqrt(static_cast<float>(points.size())), 2.f, 7.f);
    for (std::size_t i = 0; i < points.size(); ++i) {
        const auto from = positions[i];
        paint.setColor(Color(view, i));
        canvas.drawCircle(from.x(), from.y(), dot, paint);
        RecordMark({0, i}, SkRect::MakeXYWH(from.x() - 7, from.y() - 7, 14, 14), true);
        if (labels) {
            const auto  label = Around(center, radius + dot + 12, i * kCircle / points.size());
            const float left  = std::clamp(label.x() - 38, plot_.left(), plot_.right() - 76);
            Text(
                canvas,
                points[i].label_,
                SkRect::MakeXYWH(left, label.y() - 8, 76, 16),
                view.ink_,
                skia::textlayout::TextAlign::kCenter);
        }
    }
}

/**
 * @brief Allocate a weighted sector for each node and a ribbon for each connection.
 * @param canvas Borrowed chart canvas.
 * @param view Validated list of weighted relationships.
 */
void ChartPlot::DrawChord(SkCanvas& canvas, const Charts& view) {
    const auto&         points = view.series_.front().points_;
    std::vector<double> weights(points.size());
    for (const auto& link : view.links_) {
        weights[link.source_] += link.value_;
        weights[link.target_] += link.value_;
    }
    for (auto& weight : weights) {
        if (weight == 0) {
            weight = 1;
        }
    }
    const bool labels = points.size() <= 18 && plot_.width() >= 160 && plot_.height() >= 100;
    radius_           = std::min(plot_.width(), plot_.height()) * (labels ? .36f : .43f);
    hole_             = radius_ * .91f;
    const SkPoint       center{plot_.centerX(), plot_.centerY()};
    const double        gap     = std::min(3., 45. / points.size());
    const double        total   = std::accumulate(weights.begin(), weights.end(), 0.);
    const double        degrees = kCircle - gap * points.size();
    std::vector<double> cursor(points.size());
    double              start = 0;
    SkPaint             paint;
    paint.setAntiAlias(true);
    for (std::size_t i = 0; i < points.size(); ++i) {
        const auto end = start + (weights[i] / total) * degrees;
        paint.setColor(Color(view, i));
        Sector(canvas, center, radius_, hole_, start, end, paint);
        marks_.push_back({
            {0, i},
            {},
            start, end
        });
        if (labels) {
            const auto  label = Around(center, radius_ + 12, (start + end) / 2);
            const float left  = std::clamp(label.x() - 39, plot_.left(), plot_.right() - 78);
            Text(
                canvas,
                points[i].label_,
                SkRect::MakeXYWH(left, label.y() - 8, 78, 16),
                view.ink_,
                skia::textlayout::TextAlign::kCenter);
        }
        cursor[i] = start;
        start     = end + gap;
    }
    const auto circle =
        SkRect::MakeXYWH(center.x() - hole_, center.y() - hole_, 2 * hole_, 2 * hole_);
    for (const auto& link : view.links_) {
        const double sweep = (link.value_ / total) * degrees;
        const double from  = cursor[link.source_];
        cursor[link.source_] += sweep;
        const double to = cursor[link.target_];
        cursor[link.target_] += sweep;
        if (!(sweep > 0)) {
            continue;
        }
        paint.setColor(SkColorSetA(Color(view, link.source_), 108));
        SkPathBuilder path;
        path.moveTo(Around(center, hole_, from))
            .arcTo(circle, static_cast<float>(from - 90), static_cast<float>(sweep), false)
            .quadTo(center, Around(center, hole_, to))
            .arcTo(circle, static_cast<float>(to - 90), static_cast<float>(sweep), false)
            .quadTo(center, Around(center, hole_, from))
            .close();
        canvas.drawPath(path.detach(), paint);
    }
}

/**
 * @brief Allocate weighted node slots and connect those slots with flow ribbons.
 * @param canvas Borrowed chart canvas.
 * @param view Validated acyclic weighted graph.
 */
void ChartPlot::DrawSankey(SkCanvas& canvas, const Charts& view) {
    const auto&         points  = view.series_.front().points_;
    const auto          columns = Layers(view.links_, view.link_offsets_, view.topological_);
    const auto          size    = points.size();
    std::vector<double> incoming(size), outgoing(size);
    for (const auto& link : view.links_) {
        outgoing[link.source_] += link.value_;
        incoming[link.target_] += link.value_;
    }
    std::vector<double> weights(size);
    for (std::size_t node = 0; node < size; ++node) {
        const auto throughput = std::max(incoming[node], outgoing[node]);
        weights[node]         = throughput > 0 ? throughput : std::max(points[node].y_, 1.);
    }

    /*
     * Scale relative weights to avoid dividing the plot height by a subnormal flow.
     */
    const double unit = *std::ranges::max_element(weights);
    for (auto& weight : weights) {
        weight /= unit;
    }
    const auto columnWeight = [&](const auto& nodes) {
        return std::accumulate(nodes.begin(), nodes.end(), 0., [&](double total, std::size_t node) {
            return total + weights[node];
        });
    };
    const auto gapFor = [&](std::size_t count) {
        return std::min(8.f, plot_.height() * .2f / static_cast<float>(count));
    };
    double scale = plot_.height() / columnWeight(columns.front());
    for (const auto& nodes : columns) {
        scale = std::min(
            scale,
            (plot_.height() - gapFor(nodes.size()) * (nodes.size() - 1)) / columnWeight(nodes));
    }
    const float width = std::clamp(plot_.width() / (columns.size() * 6), 2.f, 12.f);
    const float spacing =
        columns.size() > 1 ? std::max(0.f, plot_.width() - width - 16) / (columns.size() - 1) : 0;
    std::vector<SkRect> slots(size);
    for (std::size_t column = 0; column < columns.size(); ++column) {
        const auto& nodes = columns[column];
        const auto  gap   = gapFor(nodes.size());
        const auto  height =
            static_cast<float>(columnWeight(nodes) * scale) + gap * (nodes.size() - 1);
        const auto x =
            columns.size() == 1 ? plot_.centerX() - width / 2 : plot_.left() + 8 + spacing * column;
        auto y = plot_.centerY() - height * .5f;
        for (auto node : nodes) {
            const auto extent = static_cast<float>(weights[node] * scale);
            slots[node]       = SkRect::MakeXYWH(x, y, width, extent);
            y += extent + gap;
        }
    }
    std::ranges::fill(incoming, 0.);
    std::ranges::fill(outgoing, 0.);
    SkPaint paint;
    paint.setAntiAlias(true);
    for (const auto& link : view.links_) {
        const auto   from = slots[link.source_], to = slots[link.target_];
        const double weight = link.value_ / unit;
        const float  start  = from.top() + static_cast<float>(outgoing[link.source_] * scale);
        const float  end    = to.top() + static_cast<float>(incoming[link.target_] * scale);
        outgoing[link.source_] += weight;
        incoming[link.target_] += weight;
        const float   height = static_cast<float>(weight * scale);
        const float   mid    = (from.right() + to.left()) / 2;
        SkPathBuilder path;
        path.moveTo(from.right(), start)
            .cubicTo(mid, start, mid, end, to.left(), end)
            .lineTo(to.left(), end + height)
            .cubicTo(mid, end + height, mid, start + height, from.right(), start + height)
            .close();
        paint.setColor(SkColorSetA(Color(view, link.source_), 90));
        canvas.drawPath(path.detach(), paint);
    }
    for (std::size_t i = 0; i < size; ++i) {
        const auto slot = slots[i];
        paint.setColor(Color(view, i));
        canvas.drawRoundRect(slot, 2, 2, paint);
        RecordMark({0, i}, slot.makeOutset(3, 0));
        if (slot.height() >= 17 && (spacing >= 48 || columns.size() == 1)) {
            const bool  end = slot.right() + 62 >= plot_.right();
            const float textWidth =
                columns.size() == 1 ? 86.f : std::min(86.f, spacing - width - 8);
            const float x = end ? slot.left() - textWidth - 5 : slot.right() + 5;
            Text(
                canvas,
                points[i].label_,
                SkRect::MakeXYWH(x, slot.centerY() - 8, textWidth, 16),
                view.ink_,
                end ? skia::textlayout::TextAlign::kRight : skia::textlayout::TextAlign::kLeft);
        }
    }
}

}
