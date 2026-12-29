/**
 * @file tree-table-view.cc
 * @brief Align expandable tree nodes with the visible columns of a virtual table.
 */

#include "table-impl.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkPathUtils.h"
#include "../../../renderer/paint-device-transform.h"

namespace XOS::UI {

/**
 * @brief Initialize the tree table view.
 */
TreeTableView::TreeTableView() {
    state_->tree_ = this;
}

/**
 * @brief Apply a declarative property or delegate an inherited attribute to the base view.
 * @param name Attribute name from the layout declaration.
 * @param value New property value.
 * @return True if the property was recognized and accepted.
 */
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

/**
 * @brief Update the indent.
 * @param width Horizontal extent in the target coordinate space.
 * @return True if the change to indent was accepted.
 */
bool TreeTableView::SetIndent(float width) {
    if (!(width >= 8 && width <= 48)) {
        return false;
    }
    if (std::exchange(state_->indent_, width) != width) {
        PositionEditor();
        Invalidate();
    }
    return true;
}

/**
 * @brief Update the show icons.
 * @param show Show for show icons.
 */
void TreeTableView::SetShowIcons(bool show) {
    if (std::exchange(state_->icons_, show) != show) {
        PositionEditor();
        Invalidate();
    }
}

/**
 * @brief Passing callbacks installs a new model. Omitting both updates the attached model.
 * @param nodes Nodes in traversal order.
 * @param read Read for nodes.
 * @param write Write for nodes.
 * @return True if the change to nodes was accepted.
 */
bool TreeTableView::SetNodes(
    std::span<const TreeNode> nodes,
    DataModel::ReadText       read,
    DataModel::WriteCells     write) {
    if (state_->reading_ || state_->submitting_) {
        return false;
    }
    if (!read && !write && state_->data_) {
        auto data = state_->data_;
        return data->SetNodes(nodes);
    }
    auto model = std::make_shared<DataModel>(std::move(read), std::move(write));
    return model->SetNodes(nodes) && SetDataModel(std::move(model));
}

/**
 * @brief Update the expanded.
 * @param id Stable row identity, independent of display order.
 * @param expanded Expanded for expanded.
 * @return True if the change to expanded was accepted.
 */
bool TreeTableView::SetExpanded(RowId id, bool expanded) {
    const auto& s    = *state_;
    const auto  data = s.data_;
    if (!data || s.reading_ || s.submitting_) {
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
    if (s.data_ != data || !data->SetExpanded(id, expanded)) {
        return false;
    }
    const auto name = expanded ? "node-expanded" : "node-collapsed";
    if (s.data_ == data && HasEventSubscriber(name)) {
        EmitEvent(name, std::to_string(id));
    }
    return true;
}

/**
 * @brief Check whether the tree table view is expanded.
 * @param id Stable row identity, independent of display order.
 * @return True when the node exposes its children.
 */
bool TreeTableView::IsExpanded(RowId id) const noexcept {
    if (!state_->data_) {
        return false;
    }
    const auto node = state_->data_->GetNode(id);
    return node && node->expandable_ && node->expanded_;
}

/**
 * @brief Read the visible count.
 * @return The current visible count.
 */
std::size_t TreeTableView::GetVisibleCount() const noexcept {
    return state_->Count();
}

/**
 * @brief Resolve a visible row to its hierarchy entry.
 * @param row Zero-based row position.
 * @return The matching row identity, or no value if unavailable.
 */
std::optional<RowId> TreeTableView::GetVisibleNode(std::size_t row) const noexcept {
    return state_->data_ ? state_->data_->IdAt(row) : std::nullopt;
}

/**
 * @brief Find the current visible position of a hierarchy entry.
 * @param id Stable row identity, independent of display order.
 * @return The matching position, or no value if unavailable.
 */
std::optional<std::size_t> TreeTableView::GetVisibleIndex(RowId id) const noexcept {
    return state_->data_ ? state_->data_->IndexOf(id) : std::nullopt;
}

/**
 * @brief Map a keyboard command to navigation or disclosure in the tree.
 * @param cell Row identity and column position.
 * @param forward True to search toward increasing indices.
 * @return True if the event was handled.
 */
bool TreeTableView::HandleTreeKey(Cell cell, bool forward) {
    const auto& data = state_->data_;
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

/**
 * @brief Locate the leading edge of the tree disclosure control.
 * @param node Node being processed in the hierarchy.
 * @return Horizontal origin of the disclosure control.
 */
float TableView::State::DisclosureLeft(const TreeNode& node) const noexcept {
    /*
     * Reserve the label and hit target even when depth exceeds the available width.
     */
    const float room  = columns_.front().width_;
    const float limit = std::max(0.f, room - (icons_ && room >= 80 ? 80.f : 60.f));
    return Edge(0) + 4 + std::min(node.depth_ * indent_, limit);
}

/**
 * @brief Compute the label origin after indentation and leading marks.
 * @param node Node being processed in the hierarchy.
 * @return Start position for the indented node label.
 */
float TableView::State::TreeTextStart(const TreeNode& node) const noexcept {
    return DisclosureLeft(node) + 19 + (icons_ && columns_.front().width_ >= 80 ? 21 : 0);
}

/**
 * @brief Locate the expand or collapse affordance for a tree row.
 * @param id Stable row identity, independent of display order.
 * @return The matching value, or no value if unavailable.
 */
std::optional<SkRect> TreeTableView::GetDisclosureBounds(RowId id) const noexcept {
    const auto& s   = *state_;
    const auto  box = GetCellBounds({id, 0});
    if (!box) {
        return {};
    }
    const auto node = s.data_->GetNode(id);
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
/**
 * @brief The four vector outlines have fixed geometry. Stroke them once, independently
 * of theme, density, position and the number of realized cells.
 * @param path File path or resource identifier.
 * @param width Horizontal extent in the target coordinate space.
 * @return Path describing the stroke outline.
 */
SkPath Outline(const SkPath& path, float width) {
    SkPaint paint;
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeCap(SkPaint::kRound_Cap);
    paint.setStrokeJoin(SkPaint::kRound_Join);
    paint.setStrokeWidth(width);
    return skpathutils::FillPathWithPaint(path, paint);
}
}

/**
 * @brief Draw hierarchy guides and the disclosure mark for a visible tree cell.
 * @param canvas Canvas borrowed for the drawing operation.
 * @param node Node being processed in the hierarchy.
 * @param top Top.
 * @param bottom Bottom.
 * @param slot Slot within the current collection.
 */
void TableView::State::PaintNode(
    SkCanvas&       canvas,
    const TreeNode& node,
    float           top,
    float           bottom,
    std::size_t     slot) {
    const float         start = DisclosureLeft(node), mid = (top + bottom) * .5f;
    SkAutoCanvasRestore restore(&canvas, true);
    canvas.translate(Axis(start + 8), mid);
    if (rtl_) {
        canvas.scale(-1, 1);
    }
    SkPaint stroke;
    if (node.depth_ && start >= Edge(0) + 4 + indent_) {
        stroke.setColor(colors_.line_);
        const Detail::DevicePixelGrid grid(canvas);
        const auto                    guide = [&](float x, float end) {
            canvas.drawRect(
                grid.Snap(SkRect::MakeLTRB(-x, top - mid, -x + grid.Width(), end)), stroke);
        };
        guide(indent_, data_->HasNextSibling(node.id_) ? bottom - mid : grid.Height());

        /*
         * Bound work by the space available for guides, even in a deeply nested outline.
         */
        auto parent = data_->ParentId(node.id_);
        for (float x = 2 * indent_; parent && x <= start - Edge(0) - 4; x += indent_) {
            if (data_->HasNextSibling(*parent)) {
                guide(x, bottom - mid);
            }
            parent = data_->ParentId(*parent);
        }
        canvas.drawRect(
            grid.Snap(SkRect::MakeLTRB(-indent_, 0, node.expandable_ ? -7.f : 4.f, grid.Height())),
            stroke);
    }

    /*
     * Raster Skia transforms paths into temporary heap objects on every draw.
     * Cache device-space geometry by viewport slot, never by logical ID. Keep
     * picture recording, perspective and GPU paths in their original space.
     */
    const auto draw = [&](OutlineSlot::Shape OutlineSlot::* member, const SkPath& source) {
        if (outlines_.empty()) {
            canvas.drawPath(source, stroke);
            return;
        }
        auto&      shape  = outlines_[slot].*member;
        const auto matrix = canvas.getLocalToDeviceAs3x3();
        if (shape.source_ != &source || shape.transform_ != matrix) {
            shape.source_    = &source;
            shape.transform_ = matrix;
            shape.path_      = source.makeTransform(matrix);
        }
        SkAutoCanvasRestore local(&canvas, true);
        canvas.resetMatrix();
        canvas.drawPath(shape.path_, stroke);
    };
    stroke.setAntiAlias(true);
    stroke.setColor(colors_.secondary_);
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
        draw(&OutlineSlot::arrow_, node.expanded_ ? open : closed);
    }
    if (!icons_ || columns_.front().width_ < 80) {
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
        const auto color = node.enabled_ ? colors_.accent_ : colors_.secondary_;
        stroke.setColor(SkColorSetA(color, node.expanded_ ? 48 : 22));
        draw(&OutlineSlot::fill_, folder);
        static const auto border =
            Outline(SkPathBuilder(folder).moveTo(1, 4.5f).lineTo(14.5f, 4.5f).detach(), 1.2f);
        stroke.setColor(color);
        draw(&OutlineSlot::icon_, border);
    } else {
        static const auto file = SkPathBuilder()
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
        draw(&OutlineSlot::icon_, outline);
    }
}
}
