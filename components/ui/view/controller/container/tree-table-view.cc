#include "table-impl.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkPathUtils.h"
#include "renderer/paint-device-transform.h"

namespace XOS::UI {

TreeTableView::TreeTableView() {
    state_->tree = this;
}

bool TreeTableView::SetAttribute(std::string_view name, std::string_view value) {
    if (name == "indent") {
        auto width = Detail::ParseNumber(value);
        return width && SetIndent(*width);
    }
    if (name == "show-icons") {
        auto flag = Detail::ParseBoolean(value);
        if (!flag) {
            return false;
        }
        SetShowIcons(*flag);
        return true;
    }
    return TableView::SetAttribute(name, value);
}

bool TreeTableView::SetIndent(float width) {
    if (!(width >= 8 && width <= 48)) {
        return false;
    }
    if (std::exchange(state_->indent, width) != width) {
        PositionEditor();
        Invalidate();
    }
    return true;
}

void TreeTableView::SetShowIcons(bool show) {
    if (std::exchange(state_->icons, show) != show) {
        PositionEditor();
        Invalidate();
    }
}

bool TreeTableView::SetNodes(
    std::span<const TreeNode> nodes,
    DataModel::ReadText       read,
    DataModel::WriteCells     write) {
    if (state_->reading || state_->submitting) {
        return false;
    }
    if (!read && !write && state_->data) {
        auto data = state_->data;
        return data->SetNodes(nodes);
    }
    auto model = std::make_shared<DataModel>(std::move(read), std::move(write));
    return model->SetNodes(nodes) && SetDataModel(std::move(model));
}

bool TreeTableView::SetExpanded(RowId id, bool expanded) {
    const auto& s    = *state_;
    const auto  data = s.data;
    if (!data || s.reading || s.submitting) {
        return false;
    }
    auto node = data->GetNode(id);
    if (!node || !node->expandable_ || !node->enabled_) {
        return false;
    }
    if (node->expanded_ == expanded) {
        return true;
    }
    if (IsEditing() && !CommitEdit()) {
        return false;
    }
    if (s.data != data || !data->SetExpanded(id, expanded)) {
        return false;
    }
    const auto name = expanded ? "node-expanded" : "node-collapsed";
    if (s.data == data && HasEventSubscriber(name)) {
        EmitEvent(name, std::to_string(id));
    }
    return true;
}

bool TreeTableView::IsExpanded(RowId id) const noexcept {
    if (!state_->data) {
        return false;
    }
    const auto node = state_->data->GetNode(id);
    return node && node->expandable_ && node->expanded_;
}

std::size_t TreeTableView::GetVisibleCount() const noexcept {
    return state_->Count();
}

std::optional<RowId> TreeTableView::GetVisibleNode(std::size_t row) const noexcept {
    return state_->data ? state_->data->IdAt(row) : std::nullopt;
}

std::optional<std::size_t> TreeTableView::GetVisibleIndex(RowId id) const noexcept {
    return state_->data ? state_->data->IndexOf(id) : std::nullopt;
}

bool TreeTableView::HandleTreeKey(Cell cell, bool forward) {
    const auto& data = state_->data;
    const auto  node = data->GetNode(cell.id_);
    if (!node) {
        return false;
    }
    if (node->expandable_ && node->expanded_ != forward) {
        SetExpanded(cell.id_, forward);
        return true;
    }
    auto target = data->ParentId(cell.id_);
    if (forward) {
        if (!node->expandable_) {
            return false;
        }
        auto row = data->EnabledRow(*data->IndexOf(cell.id_) + 1, true);
        if (!row) {
            return false;
        }
        target = data->IdAt(*row);
        if (data->GetNode(*target)->depth_ <= node->depth_) {
            return false;
        }
    } else {
        while (target && !data->IsRowEnabled(*target)) {
            target = data->ParentId(*target);
        }
    }
    if (!target) {
        return false;
    }
    const Cell next{*target, 0};
    return SelectCell(next) && RevealCell(next);
}

float TableView::State::DisclosureLeft(const TreeNode& node) const noexcept {
    // Reserve the label and hit target even when depth exceeds the available width.
    const float room  = columns.front().width_;
    const float limit = std::max(0.f, room - (icons && room >= 80 ? 80.f : 60.f));
    return Edge(0) + 4 + std::min(node.depth_ * indent, limit);
}

float TableView::State::TreeTextStart(const TreeNode& node) const noexcept {
    return DisclosureLeft(node) + 19 + (icons && columns.front().width_ >= 80 ? 21 : 0);
}

std::optional<SkRect> TreeTableView::GetDisclosureBounds(RowId id) const noexcept {
    const auto& s   = *state_;
    const auto  box = GetCellBounds({id, 0});
    if (!box) {
        return {};
    }
    const auto node = s.data->GetNode(id);
    if (!node || !node->expandable_) {
        return {};
    }
    const float left = s.DisclosureLeft(*node);
    auto        rect = s.Rect(left - 2, box->top(), left + 18, box->bottom());
    if (!rect.intersect(*box)) {
        return {};
    }
    return rect;
}

namespace {
// The four vector outlines have fixed geometry. Stroke them once, independently
// of theme, density, position and the number of realized cells.
SkPath Outline(const SkPath& path, float width) {
    SkPaint paint;
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeCap(SkPaint::kRound_Cap);
    paint.setStrokeJoin(SkPaint::kRound_Join);
    paint.setStrokeWidth(width);
    return skpathutils::FillPathWithPaint(path, paint);
}
}

void TableView::State::PaintNode(
    SkCanvas&       canvas,
    const TreeNode& node,
    float           top,
    float           bottom,
    std::size_t     slot) {
    const float         start = DisclosureLeft(node), mid = (top + bottom) * .5f;
    SkAutoCanvasRestore restore(&canvas, true);
    canvas.translate(Axis(start + 8), mid);
    if (rtl) {
        canvas.scale(-1, 1);
    }
    SkPaint stroke;
    if (node.depth_ && start >= Edge(0) + 4 + indent) {
        stroke.setColor(colors.line);
        const Detail::DevicePixelGrid grid(canvas);
        const auto                    guide = [&](float x, float end) {
            canvas.drawRect(
                grid.Snap(SkRect::MakeLTRB(-x, top - mid, -x + grid.Width(), end)), stroke);
        };
        guide(indent, data->HasNextSibling(node.id_) ? bottom - mid : grid.Height());
        // Bound work by the space available for guides, even in a deeply nested outline.
        auto parent = data->ParentId(node.id_);
        for (float x = 2 * indent; parent && x <= start - Edge(0) - 4; x += indent) {
            if (data->HasNextSibling(*parent)) {
                guide(x, bottom - mid);
            }
            parent = data->ParentId(*parent);
        }
        canvas.drawRect(
            grid.Snap(SkRect::MakeLTRB(-indent, 0, node.expandable_ ? -7.f : 4.f, grid.Height())),
            stroke);
    }
    // Raster Skia transforms paths into temporary heap objects on every draw.
    // Cache device-space geometry by viewport slot, never by logical ID. Keep
    // picture recording, perspective and GPU paths in their original space.
    const auto draw = [&](OutlineSlot::Shape OutlineSlot::* member, const SkPath& source) {
        if (outlines.empty()) {
            canvas.drawPath(source, stroke);
            return;
        }
        auto&      shape  = outlines[slot].*member;
        const auto matrix = canvas.getLocalToDeviceAs3x3();
        if (shape.source != &source || shape.transform != matrix) {
            shape.source    = &source;
            shape.transform = matrix;
            shape.path      = source.makeTransform(matrix);
        }
        SkAutoCanvasRestore local(&canvas, true);
        canvas.resetMatrix();
        canvas.drawPath(shape.path, stroke);
    };
    stroke.setAntiAlias(true);
    stroke.setColor(colors.secondary);
    if (node.expandable_) {
        static const auto closed = Outline(
            SkPath::Polygon(
                {
                    {-1.5f, -3.5f},
                    {    2,     0},
                    {-1.5f,  3.5f}
        },
                false),
            1.55f);
        static const auto open = Outline(
            SkPath::Polygon(
                {
                    {-3.5f, -1.5f},
                    {    0,     2},
                    { 3.5f, -1.5f}
        },
                false),
            1.55f);
        draw(&OutlineSlot::arrow, node.expanded_ ? open : closed);
    }
    if (!icons || columns.front().width_ < 80) {
        return;
    }
    canvas.translate(11, -6);
    if (node.expandable_) {
        static const auto folder = SkPathBuilder()
                                       .moveTo(1, 10)
                                       .lineTo(1, 2)
                                       .quadTo(1, .5f, 2.5f, .5f)
                                       .lineTo(6, .5f)
                                       .lineTo(8, 2.5f)
                                       .lineTo(13, 2.5f)
                                       .quadTo(14.5f, 2.5f, 14.5f, 4)
                                       .lineTo(14.5f, 10)
                                       .quadTo(14.5f, 11.5f, 13, 11.5f)
                                       .lineTo(2.5f, 11.5f)
                                       .quadTo(1, 11.5f, 1, 10)
                                       .close()
                                       .detach();
        const auto        color  = node.enabled_ ? colors.accent : colors.secondary;
        stroke.setColor(SkColorSetA(color, node.expanded_ ? 48 : 22));
        draw(&OutlineSlot::fill, folder);
        static const auto border =
            Outline(SkPathBuilder(folder).moveTo(1, 4.5f).lineTo(14.5f, 4.5f).detach(), 1.2f);
        stroke.setColor(color);
        draw(&OutlineSlot::icon, border);
    } else {
        static const auto file    = SkPathBuilder()
                                        .moveTo(3, 1)
                                        .quadTo(3, -.5f, 4.5f, -.5f)
                                        .lineTo(9, -.5f)
                                        .lineTo(13, 3.5f)
                                        .lineTo(13, 11)
                                        .quadTo(13, 12.5f, 11.5f, 12.5f)
                                        .lineTo(4.5f, 12.5f)
                                        .quadTo(3, 12.5f, 3, 11)
                                        .close()
                                        .moveTo(9, -.5f)
                                        .lineTo(9, 3.5f)
                                        .lineTo(13, 3.5f)
                                        .moveTo(6, 7)
                                        .lineTo(10, 7)
                                        .moveTo(6, 9.5f)
                                        .lineTo(9, 9.5f)
                                        .detach();
        static const auto outline = Outline(file, 1.05f);
        draw(&OutlineSlot::icon, outline);
    }
}
}
