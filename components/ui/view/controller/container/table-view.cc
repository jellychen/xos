#include "table-impl.h"
#include "common/strings/utf8.h"

#include <charconv>

namespace XOS::UI {
namespace {
template <typename F>
bool ForParts(std::string_view text, F apply) {
    std::size_t i = 0;
    while (true) {
        const auto next = text.find('|');
        if (!next || text.empty() || !apply(i++, text.substr(0, next))) {
            return false;
        }
        if (next == text.npos) {
            return true;
        }
        text.remove_prefix(next + 1);
    }
}

bool ValidWidth(float width) {
    return width >= 44 && width <= 32767;
}
}

TableView::TableView() : ElementGroup(true), state_(std::make_unique<State>()) {
    SetClipToOutline(true);
}

TableView::~TableView() = default;

bool TableView::SetAttribute(std::string_view name, std::string_view value) {
    auto& s = *state_;
    if (name == "columns") {
        bool        same  = true;
        std::size_t count = 0;
        if (!ForParts(value, [&](std::size_t index, std::string_view title) {
                same &= index < s.columns.size() && s.columns[index].title_ == title;
                return ++count <= DataModel::MaxRows;
            })) {
            return false;
        }
        if (same && count == s.columns.size()) {
            return true;
        }
        std::vector<Column> columns;
        columns.reserve(count);
        ForParts(value, [&](std::size_t index, std::string_view title) {
            columns.push_back(
                {std::string(title),
                 index < s.columns.size() ? s.columns[index].width_ : 144.f,
                 index >= s.columns.size() || s.columns[index].editable_});
            return true;
        });
        return SetColumns(columns);
    }
    if (name == "column-editable") {
        bool        same  = true;
        std::size_t count = 0;
        if (!ForParts(
                value,
                [&](std::size_t i, std::string_view part) {
                    const auto editable = Detail::ParseBoolean(part);
                    if (i >= s.columns.size() || !editable) {
                        return false;
                    }
                    ++count;
                    same &= s.columns[i].editable_ == *editable;
                    return true;
                }) ||
            count != s.columns.size()) {
            return false;
        }
        if (same) {
            return true;
        }
        auto columns = s.columns;
        ForParts(value, [&](std::size_t i, std::string_view part) {
            columns[i].editable_ = *Detail::ParseBoolean(part);
            return true;
        });
        return SetColumns(columns);
    }
    if (name == "column-widths") {
        bool        same  = true;
        std::size_t count = 0;
        if (!ForParts(
                value,
                [&](std::size_t i, std::string_view part) {
                    const auto width = Detail::ParseNumber(part);
                    if (!width || !ValidWidth(*width) || i >= s.columns.size()) {
                        return false;
                    }
                    same &= s.columns[i].width_ == *width;
                    ++count;
                    return true;
                }) ||
            count != s.columns.size()) {
            return false;
        }
        if (same) {
            return true;
        }
        auto columns = s.columns;
        ForParts(value, [&](std::size_t i, std::string_view part) {
            columns[i].width_ = *Detail::ParseNumber(part);
            return true;
        });
        return SetColumns(columns);
    }
    if (name == "frozen-columns") {
        std::size_t count = 0;
        auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), count);
        return error == std::errc{} && end == value.data() + value.size() &&
               SetFrozenColumns(count);
    }
    if (name == "row-height" || name == "header-height" || name == "font-size") {
        const auto number = Detail::ParseNumber(value);
        if (!number) {
            return false;
        }
        if (name == "row-height") {
            return SetRowHeight(*number);
        }
        if (name == "header-height") {
            return SetHeaderHeight(*number);
        }
        if (!(*number >= 8 && *number <= 96)) {
            return false;
        }
        if (std::exchange(s.font_size, *number) != *number) {
            PositionEditor();
            Invalidate();
        }
        return true;
    }
    if (name == "editable" || name == "sortable" || name == "resizable" || name == "column-lines" ||
        name == "smooth-scrolling") {
        auto flag = Detail::ParseBoolean(value);
        if (!flag) {
            return false;
        }
        if (name == "editable") {
            SetEditable(*flag);
        } else if (name == "sortable") {
            SetSortable(*flag);
        } else if (name == "resizable") {
            s.resizable = *flag;
        } else if (name == "smooth-scrolling") {
            s.motion_x.SetEnabled(*flag);
            s.motion_y.SetEnabled(*flag);
        } else if (std::exchange(s.grid, *flag) != *flag) {
            Invalidate();
        }
        return true;
    }
    if (name == "empty-text") {
        if (s.empty != value) {
            s.empty = value;
            Invalidate();
        }
        return true;
    }
    auto&    colors = s.colors;
    SkColor* slot   = name == "text-color"              ? &colors.ink
                      : name == "header-text-color"     ? &colors.secondary
                      : name == "header-background"     ? &colors.header
                      : name == "row-hover-color"       ? &colors.hover
                      : name == "row-selection-color"   ? &colors.highlight
                      : name == "grid-color"            ? &colors.line
                      : name == "accent-color"          ? &colors.accent
                      : name == "scrollbar-thumb-color" ? &colors.thumb
                                                        : nullptr;
    if (slot) {
        const auto color = Detail::ParseColor(value);
        if (!color) {
            return false;
        }
        if (std::exchange(*slot, *color) != *color) {
            if (s.editor) {
                PositionEditor();
            }
            Invalidate();
        }
        return true;
    }
    return ElementGroup::SetAttribute(name, value);
}

bool TableView::SetDataModel(std::shared_ptr<DataModel> model) {
    auto& s = *state_;
    if (s.data == model) {
        return true;
    }
    if (s.reading || s.submitting || (model && weak_from_this().expired())) {
        return false;
    }
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    if (s.tree && model && !model->IsHierarchical()) {
        return false;
    }
#endif
    EndEdit(false);
    s.observer.Reset();
    s.data     = std::move(model);
    s.previous = {};
    if (s.data) {
        s.previous = s.data->Selection().Current();
        s.observer = s.data->Observe([weak = weak_from_this()](const auto& change) {
            if (auto view = weak.lock()) {
                static_cast<TableView&>(*view).Changed(change);
            }
        });
    }
    s.x = s.y = 0;
    s.anchor = s.current = 0;
    s.hover.reset();
    s.last_click.reset();
    s.sort.reset();
    s.drag = State::Drag::NONE;
    s.Forget(0, DataModel::MaxRows);
    OnScrollCancelled();
    ++s.generation;
    ++s.paste;
    Geometry();
    InvalidateAccessibilityTree();
    Invalidate();
    return true;
}

std::shared_ptr<DataModel> TableView::GetDataModel() const noexcept {
    return state_->data;
}

bool TableView::SetColumns(std::span<const Column> columns) {
    auto& s = *state_;
    if (s.reading || s.submitting || columns.size() > DataModel::MaxRows) {
        return false;
    }
    if (std::ranges::equal(columns, s.columns)) {
        return true;
    }
    std::vector<float> widths;
    widths.reserve(columns.size());
    for (const auto& column : columns) {
        if (column.title_.empty() || column.title_.find('\0') != std::string::npos ||
            !Common::IsValidUtf8(column.title_) || !ValidWidth(column.width_)) {
            return false;
        }
        widths.push_back(column.width_);
    }
    Detail::ListRowHeights index;
    if (!index.Assign(widths)) {
        return false;
    }
    std::vector<Column> next(columns.begin(), columns.end());
    const bool retitle = next.size() != s.columns.size() ||
                         !std::ranges::equal(next, s.columns, {}, &Column::title_, &Column::title_);
    if (retitle || (s.editing && !next[s.editing->column_].editable_)) {
        EndEdit(false);
    }
    s.columns = std::move(next);
    s.widths  = std::move(index);
    if (retitle) {
        s.cache.clear();
        s.cache.resize(s.columns.size());
        s.cached = {};
        s.sort.reset();
        s.frozen  = std::min(s.frozen, s.columns.size());
        s.current = s.anchor = std::min(s.current, s.columns.empty() ? 0 : s.columns.size() - 1);
        s.last_click.reset();
        ++s.generation;
        ++s.paste;
    }
    s.drag = State::Drag::NONE;
    s.motion_x.Cancel();
    Geometry();
    InvalidateAccessibilityTree();
    Invalidate();
    return true;
}

std::span<const TableView::Column> TableView::GetColumns() const noexcept {
    return state_->columns;
}

bool TableView::SetColumnWidth(std::size_t column, float width) {
    auto& s = *state_;
    if (s.reading || column >= s.columns.size() || !ValidWidth(width)) {
        return false;
    }
    if (s.columns[column].width_ == width) {
        return true;
    }
    const auto anchor = s.visible.first_column_;
    const auto start  = s.Left(anchor);
    if (!s.widths.SetRange(column, std::span(&width, 1))) {
        return false;
    }
    s.columns[column].width_ = width;
    if (column >= s.visible.frozen_ && column < anchor) {
        s.x += s.Left(anchor) - start;
    }
    s.motion_x.Cancel();
    Geometry();
    InvalidateAccessibilityTree();
    Invalidate();
    return true;
}

bool TableView::SetFrozenColumns(std::size_t count) {
    auto& s = *state_;
    if (count > s.columns.size() || s.reading) {
        return false;
    }
    if (std::exchange(s.frozen, count) != count) {
        Geometry();
        Invalidate();
        InvalidateAccessibilityTree();
    }
    return true;
}

bool TableView::SetRowHeight(float height) {
    auto& s = *state_;
    if (!(height >= 18 && height <= 4096) || s.reading) {
        return false;
    }
    if (s.row_height != height) {
        s.y          = s.y / s.row_height * height;
        s.row_height = height;
        s.motion_y.Cancel();
        Geometry();
        Invalidate();
        InvalidateAccessibilityTree();
    }
    return true;
}

bool TableView::SetHeaderHeight(float height) {
    auto& s = *state_;
    if (!(height == 0 || (height >= 18 && height <= 4096)) || s.reading) {
        return false;
    }
    if (std::exchange(s.header_height, height) != height) {
        Geometry();
        Invalidate();
        InvalidateAccessibilityTree();
    }
    return true;
}

void TableView::SetEditable(bool enabled) {
    auto& s = *state_;
    if (std::exchange(s.editable, enabled) != enabled) {
        ++s.paste;
        if (!enabled) {
            EndEdit(false);
        }
    }
}

void TableView::SetSortable(bool enabled) {
    auto& s = *state_;
    if (std::exchange(s.sortable, enabled) != enabled) {
        if (!enabled) {
            s.sort.reset();
        }
        Invalidate();
    }
}

bool TableView::RequestSort(std::size_t column) {
    auto& s = *state_;
    if (!s.sortable || column >= s.columns.size() || s.reading ||
        !HasEventSubscriber("sort-requested")) {
        return false;
    }
    if (s.editing && !CommitEdit()) {
        return false;
    }
    if (!s.sortable || column >= s.columns.size() || s.submitting) {
        return false;
    }
    const auto previous = s.sort;
    s.sort              = Sort{column, s.sort && s.sort->column_ == column && !s.sort->descending_};
    Invalidate();
    if (!EmitEvent("sort-requested", static_cast<double>(column))) {
        if (s.sortable && (!previous || previous->column_ < s.columns.size())) {
            s.sort = previous;
        }
        return false;
    }
    return true;
}

std::optional<TableView::Sort> TableView::GetSort() const noexcept {
    return state_->sort;
}

void TableView::State::Compute() {
    const auto   total = Left(columns.size());
    const double all   = Top(Count());
    const auto   full  = std::max(0.f, height - header_height);
    vertical           = all > full;
    horizontal         = total > width - (vertical ? gutter : 0.f);
    vertical           = all > std::max(0.f, full - (horizontal ? gutter : 0.f));
    horizontal         = total > std::max(0.f, width - (vertical ? gutter : 0.f));
    body               = std::max(0.f, full - (horizontal ? gutter : 0.f));
    const float avail  = std::max(0.f, width - (vertical ? gutter : 0.f));
    limit_x            = std::max(0., total - avail);
    limit_y            = std::max(0., all - body);
    x                  = std::clamp(x, 0., limit_x);
    y                  = std::clamp(y, 0., limit_y);
    visible            = {};
    pin                = 0;
    if (avail <= 0 || columns.empty()) {
        return;
    }
    // At narrow widths temporarily release trailing pins. Always leave a
    // usable lane to bring an unpinned column or the editor into view.
    visible.frozen_ = horizontal
                          ? std::min(frozen, widths.Find(std::max(0.f, avail - min_width), false))
                          : frozen;
    pin             = static_cast<float>(Left(visible.frozen_));
    visible.first_column_ = std::max(visible.frozen_, widths.Find(x + pin, false));
    visible.end_column_   = std::min(columns.size(), widths.Find(x + avail, true));
    if (body > 0) {
        visible.first_row_ =
            std::min(Count(), static_cast<std::size_t>(std::floor(y / row_height)));
        visible.end_row_ =
            static_cast<std::size_t>(std::min<double>(Count(), std::ceil((y + body) / row_height)));
    }
}

void TableView::Geometry() {
    auto& s  = *state_;
    s.width  = std::max(0.f, GetBounds().width());
    s.height = std::max(0.f, GetBounds().height());
    s.rtl    = GetWritingDirection() == YGDirectionRTL;
    s.Compute();
    PositionEditor();
}

void TableView::OnLayout() {
    const auto before = state_->visible;
    Geometry();
    if (before != state_->visible) {
        InvalidateAccessibilityTree();
    }
}

TableView::Viewport TableView::GetViewport() const noexcept {
    return state_->visible;
}

double TableView::GetScrollX() const noexcept {
    return state_->x;
}

double TableView::GetScrollY() const noexcept {
    return state_->y;
}

void TableView::ScrollTo(double x, double y) {
    if (!std::isfinite(x) || !std::isfinite(y) || state_->reading) {
        return;
    }
    OnScrollCancelled();
    Offset(x, y);
}

void TableView::Offset(double x, double y) {
    auto& s = *state_;
    x       = std::clamp(x, 0., s.limit_x);
    y       = std::clamp(y, 0., s.limit_y);
    if (s.x == x && s.y == y) {
        return;
    }
    s.x = x;
    s.y = y;
    s.hover.reset();
    s.Compute();
    PositionEditor();
    Invalidate();
    InvalidateAccessibilityTree();
    if (HasEventSubscriber("scroll-changed")) {
        EmitEvent("scroll-changed", s.y);
    }
}

std::optional<std::size_t> TableView::State::ColumnAt(float px) const noexcept {
    auto u = Axis(px);
    if (!(u >= 0 && u < width - (vertical ? gutter : 0.f))) {
        return {};
    }
    const auto column = widths.Find(u + (u < pin ? 0. : x), false);
    if (column >= columns.size()) {
        return {};
    }
    return column;
}

std::optional<TableView::Cell> TableView::CellAt(SkPoint point) const noexcept {
    const auto& s = *state_;
    if (!point.isFinite() || !s.data || point.y() < s.header_height ||
        point.y() >= s.header_height + s.body) {
        return {};
    }
    auto col = s.ColumnAt(point.x());
    if (!col) {
        return {};
    }
    const auto row = static_cast<std::size_t>((s.y + (point.y() - s.header_height)) / s.row_height);
    if (auto id = s.data->IdAt(row)) {
        return Cell{*id, *col};
    }
    return {};
}

std::optional<SkRect> TableView::GetCellBounds(Cell cell) const noexcept {
    const auto& s = *state_;
    if (!s.data || !State::Contains(s.visible, cell.column_)) {
        return {};
    }
    const auto row = s.data->IndexOf(cell.id_);
    if (!row || *row < s.visible.first_row_ || *row >= s.visible.end_row_) {
        return {};
    }
    auto       left  = s.Edge(cell.column_);
    auto       top   = static_cast<float>(s.Top(*row) - s.y) + s.header_height;
    const auto start = cell.column_ < s.visible.frozen_ ? 0.f : s.pin;
    auto       rect  = s.Rect(
        std::max(start, left),
        std::max(s.header_height, top),
        std::min(
            s.width - (s.vertical ? State::gutter : 0.f), left + s.columns[cell.column_].width_),
        std::min(s.header_height + s.body, top + s.row_height));
    if (rect.isEmpty()) {
        return {};
    }
    return rect;
}

bool TableView::RevealCell(Cell cell) {
    auto& s = *state_;
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    if (s.tree && !s.reading && s.data && cell.column_ < s.columns.size() &&
        !s.data->IndexOf(cell.id_)) {
        const auto data = s.data;
        if (!data->RevealNode(cell.id_) || data != s.data) {
            return false;
        }
    }
#endif
    if (!s.Valid(cell) || s.reading) {
        return false;
    }
    const auto row = *s.data->IndexOf(cell.id_);
    auto       x = s.x, y = s.y;
    if (cell.column_ >= s.visible.frozen_) {
        const auto w     = std::max(0.f, s.width - (s.vertical ? State::gutter : 0.f) - s.pin);
        const auto left  = s.Left(cell.column_) - s.pin;
        const auto right = left + s.columns[cell.column_].width_;
        if (left < x || right - left > w) {
            x = left;
        } else if (right > x + w) {
            x = right - w;
        }
    }
    const auto top = s.Top(row);
    if (top < y || s.row_height > s.body) {
        y = top;
    } else if (top + s.row_height > y + s.body) {
        y = top + s.row_height - s.body;
    }
    ScrollTo(x, y);
    return true;
}

std::optional<TableView::Cell> TableView::GetCurrentCell() const noexcept {
    const auto& s = *state_;
    if (!s.data || s.current >= s.columns.size()) {
        return {};
    }
    if (auto id = s.data->Selection().Current()) {
        return Cell{*id, s.current};
    }
    return {};
}

bool TableView::IsCellSelected(Cell cell) const noexcept {
    const auto& s = *state_;
    return s.data && cell.column_ < s.columns.size() &&
           cell.column_ >= std::min(s.anchor, s.current) &&
           cell.column_ <= std::max(s.anchor, s.current) && s.data->Selection().Contains(cell.id_);
}

bool TableView::SelectCell(Cell cell, bool extend) {
    auto& s = *state_;
    if (s.reading || s.selecting || s.submitting || !s.Valid(cell) ||
        (s.data->IsHierarchical() && !s.data->IsRowEnabled(cell.id_))) {
        return false;
    }
    if (s.editing && *s.editing != cell && !CommitEdit()) {
        return false;
    }
    const auto data = s.data;
    if (!s.Valid(cell)) {
        return false;
    }
    const auto old      = GetCurrentCell();
    const auto previous = s.anchor;
    const auto column   = s.current;
    if (!extend || !old) {
        s.anchor = cell.column_;
    }
    s.current   = cell.column_;
    s.selecting = true;
    const auto selected =
        extend ? data->Selection().Extend(cell.id_) : data->Selection().Select(cell.id_);
    s.selecting = false;
    if (s.data != data || !s.Valid(cell)) {
        return false;
    }
    if (!selected) {
        s.anchor  = previous;
        s.current = column;
        return false;
    }
    if (old != cell || previous != s.anchor) {
        ++s.paste;
        Invalidate();
        InvalidateAccessibilityTree();
        if (HasEventSubscriber("current-cell-changed")) {
            EmitEvent("current-cell-changed", static_cast<double>(cell.column_));
        }
    }
    return s.data == data && GetCurrentCell() == cell;
}

void TableView::Changed(const DataModel::Change& change) {
    using Kind = DataModel::Change::Kind;
    auto& s    = *state_;
    auto  data = s.data;
    ++s.paste;
    if (s.editing && !s.submitting) {
        const auto row = data->IndexOf(s.editing->id_);
        if (!row || change.kind_ == Kind::RESET || data->Selection().Current() != s.editing->id_ ||
            (change.kind_ == Kind::UPDATE && *row >= change.first_ &&
             *row - change.first_ < change.count_)) {
            EndEdit(false);
        }
    }
    if (s.data != data) {
        return;
    }
    if (change.kind_ == Kind::UPDATE) {
        s.Forget(change.first_, change.count_);
        InvalidateAccessibilityTree();
        if (change.first_ + change.count_ > s.visible.first_row_ &&
            change.first_ < s.visible.end_row_) {
            Invalidate();
        }
        return;
    }
    if (change.kind_ != Kind::SELECTION) {
        ++s.generation;
        s.drag = State::Drag::NONE;
        s.hover.reset();
        s.last_click.reset();
        if (change.kind_ == Kind::RESET) {
            s.Forget(0, DataModel::MaxRows);
        }
        if (change.kind_ == Kind::ERASE) {
            s.Forget(0, 0);  // Discard IDs no longer in the model.
        }
        if (change.kind_ != Kind::MOVE) {
            const auto first = static_cast<std::size_t>(s.y / s.row_height);
            if (auto id = change.PreviousId(first)) {
                auto row = data->IndexOf(*id);
                if (!row && data->IsHierarchical() && change.kind_ == Kind::ERASE &&
                    change.first_) {
                    row = change.first_ - 1;
                }
                if (row) {
                    const auto delta = s.Top(*row) - s.Top(first);
                    s.y += delta;
                    s.motion_y.Translate(delta);
                }
            }
        }
        Geometry();
    }
    Invalidate();
    InvalidateAccessibilityTree();
    if (!change.selection_changed_ || s.data != data) {
        return;
    }
    if (!s.selecting) {
        s.anchor = s.current;
    }
    const auto current = data->Selection().Current();
    const auto old     = std::exchange(s.previous, current);
    if (HasEventSubscriber("selection-set-changed")) {
        EmitEvent("selection-set-changed", static_cast<double>(data->Selection().Count()));
    }
    if (s.data == data && current != old && HasEventSubscriber("selection-changed")) {
        EmitEvent("selection-changed", current ? std::to_string(*current) : std::string{});
    }
    if (!s.selecting && s.data == data && current != old &&
        HasEventSubscriber("current-cell-changed")) {
        EmitEvent("current-cell-changed", static_cast<double>(s.current));
    }
}

AccessibilityRole TableView::GetAccessibilityRole() const noexcept {
    return AccessibilityRole::LIST;
}

void TableView::DescribeAccessibility(AccessibilityNode& node) const {
    const auto&       s = *state_;
    AccessibilityList list{.generation_ = s.generation};
    list.count_         = s.Count();
    list.visible_begin_ = s.visible.first_row_;
    list.visible_end_   = s.visible.end_row_;
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    list.outline_ = s.tree != nullptr;
#endif
    node.list_ = list;
}

std::optional<AccessibilityNode> TableView::DescribeAccessibilityRow(AccessibilityRowId row) const {
    const auto& s    = *state_;
    auto        data = s.data;
    if (row.generation_ != s.generation || row.index_ >= s.Count() || s.columns.empty() ||
        s.reading) {
        return {};
    }
    const auto id   = *data->IdAt(row.index_);
    const auto col  = std::min(s.current, s.columns.size() - 1);
    auto       name = s.columns[col].title_ + " · ";
    name += data->TextAt(row.index_, col);
    if (data != s.data || row.generation_ != s.generation) {
        return {};
    }
    const auto        top     = static_cast<float>(s.Top(row.index_) - s.y) + s.header_height;
    const bool        enabled = IsEnabled() && data->IsRowEnabled(id);
    AccessibilityNode result{
        .role_   = AccessibilityRole::ROW,
        .bounds_ = s.Rect(0, top, s.width - (s.vertical ? State::gutter : 0.f), top + s.row_height),
        .name_   = std::move(name),
        .value_  = data->Selection().Contains(id),
        .enabled_       = enabled,
        .row_pressable_ = enabled};
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    if (s.tree) {
        const auto node = data->GetNode(id);
        if (!node) {
            return {};
        }
        result.row_level_      = node->depth_;
        result.row_expandable_ = node->expandable_;
        result.expanded_       = node->expandable_ && node->expanded_;
    }
#endif
    return result;
}

std::optional<AccessibilityRowId> TableView::HitTestAccessibilityRow(SkPoint point) const noexcept {
    if (auto cell = CellAt(point)) {
        return AccessibilityRowId{state_->generation, *state_->data->IndexOf(cell->id_)};
    }
    return {};
}

bool TableView::PerformAccessibilityRowAction(AccessibilityRowId row, AccessibilityAction action) {
    const auto& s = *state_;
    if (!IsEnabled() || row.generation_ != s.generation || row.index_ >= s.Count() ||
        s.columns.empty()) {
        return false;
    }
    Cell cell{*s.data->IdAt(row.index_), s.current};
    if (action == AccessibilityAction::SCROLL_TO_VISIBLE) {
        return RevealCell(cell);
    }
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    if (s.tree &&
        (action == AccessibilityAction::EXPAND || action == AccessibilityAction::COLLAPSE)) {
        return s.tree->SetExpanded(cell.id_, action == AccessibilityAction::EXPAND);
    }
#endif
    if (action != AccessibilityAction::PRESS || !SelectCell(cell)) {
        return false;
    }
    RevealCell(cell);
    Activate(cell);
    return true;
}
}
