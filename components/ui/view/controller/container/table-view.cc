/**
 * @file table-view.cc
 * @brief Present a virtualized grid of cells backed by stable row identifiers.
 */

#include "table-impl.h"
#include "common/strings/utf8.h"

#include <charconv>

namespace XOS::UI {
namespace {
/**
 * @brief Visit the visible regions of the table with their respective clips.
 * @param text Text supplied by the caller.
 * @param apply Apply.
 * @return True if the operation succeeds.
 */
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

/**
 * @brief Validate a table column width against the supported layout range.
 * @param width Horizontal extent in the target coordinate space.
 * @return True if the column width is within its permitted range.
 */
bool ValidWidth(float width) {
    return width >= 44 && width <= 32767;
}
}

/**
 * @brief Initialize the table view.
 */
TableView::TableView() : ElementGroup(true), state_(std::make_unique<State>()) {
    SetClipToOutline(true);
}

/**
 * @brief Release the resources retained by the table view instance.
 */
TableView::~TableView() = default;

/**
 * @brief Apply a declarative property or delegate an inherited attribute to the base view.
 * @param name Attribute name from the layout declaration.
 * @param value New property value.
 * @return True if the property was recognized and accepted.
 */
bool TableView::SetAttribute(std::string_view name, std::string_view value) {
    auto& s = *state_;
    if (name == "columns") {
        bool        same  = true;
        std::size_t count = 0;
        if (!ForParts(value, [&](std::size_t index, std::string_view title) {
                same &= index < s.columns_.size() && s.columns_[index].title_ == title;
                return ++count <= DataModel::max_rows_;
            })) {
            return false;
        }
        if (same && count == s.columns_.size()) {
            return true;
        }
        std::vector<Column> columns;
        columns.reserve(count);
        ForParts(value, [&](std::size_t index, std::string_view title) {
            columns.push_back(
                {std::string(title),
                 index < s.columns_.size() ? s.columns_[index].width_ : 144.f,
                 index >= s.columns_.size() || s.columns_[index].editable_});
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
                    if (i >= s.columns_.size() || !editable) {
                        return false;
                    }
                    ++count;
                    same &= s.columns_[i].editable_ == *editable;
                    return true;
                }) ||
            count != s.columns_.size()) {
            return false;
        }
        if (same) {
            return true;
        }
        auto columns = s.columns_;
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
                    if (!width || !ValidWidth(*width) || i >= s.columns_.size()) {
                        return false;
                    }
                    same &= s.columns_[i].width_ == *width;
                    ++count;
                    return true;
                }) ||
            count != s.columns_.size()) {
            return false;
        }
        if (same) {
            return true;
        }
        auto columns = s.columns_;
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
        if (std::exchange(s.font_size_, *number) != *number) {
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
            s.resizable_ = *flag;
        } else if (name == "smooth-scrolling") {
            s.motion_x_.SetEnabled(*flag);
            s.motion_y_.SetEnabled(*flag);
        } else if (std::exchange(s.grid_, *flag) != *flag) {
            Invalidate();
        }
        return true;
    }
    if (name == "empty-text") {
        if (s.empty_ != value) {
            s.empty_ = value;
            Invalidate();
        }
        return true;
    }
    auto&    colors = s.colors_;
    SkColor* slot   = name == "text-color"              ? &colors.ink_
                      : name == "header-text-color"     ? &colors.secondary_
                      : name == "header-background"     ? &colors.header_
                      : name == "row-hover-color"       ? &colors.hover_
                      : name == "row-selection-color"   ? &colors.highlight_
                      : name == "grid-color"            ? &colors.line_
                      : name == "accent-color"          ? &colors.accent_
                      : name == "scrollbar-thumb-color" ? &colors.thumb_
                                                        : nullptr;
    if (slot) {
        const auto color = Detail::ParseColor(value);
        if (!color) {
            return false;
        }
        if (std::exchange(*slot, *color) != *color) {
            if (s.editor_) {
                PositionEditor();
            }
            Invalidate();
        }
        return true;
    }
    return ElementGroup::SetAttribute(name, value);
}

/**
 * @brief Update the data model.
 * @param model Model supplying the row data.
 * @return True if the change to data model was accepted.
 */
bool TableView::SetDataModel(std::shared_ptr<DataModel> model) {
    auto& s = *state_;
    if (s.data_ == model) {
        return true;
    }
    if (s.reading_ || s.submitting_ || (model && weak_from_this().expired())) {
        return false;
    }
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    if (s.tree_ && model && !model->IsHierarchical()) {
        return false;
    }
#endif
    EndEdit(false);
    s.observer_.Reset();
    s.data_     = std::move(model);
    s.previous_ = {};
    if (s.data_) {
        s.previous_ = s.data_->Selection().Current();
        s.observer_ = s.data_->Observe([weak = weak_from_this()](const auto& change) {
            if (auto view = weak.lock()) {
                static_cast<TableView&>(*view).Changed(change);
            }
        });
    }
    s.x_ = s.y_ = 0;
    s.anchor_ = s.current_ = 0;
    s.hover_.reset();
    s.last_click_.reset();
    s.sort_.reset();
    s.drag_ = State::Drag::NONE;
    s.Forget(0, DataModel::max_rows_);
    OnScrollCancelled();
    ++s.generation_;
    ++s.paste_;
    Geometry();
    InvalidateAccessibilityTree();
    Invalidate();
    return true;
}

/**
 * @brief Read the data model.
 * @return Shared data model, or null if unavailable.
 */
std::shared_ptr<DataModel> TableView::GetDataModel() const noexcept {
    return state_->data_;
}

/**
 * @brief Update the columns.
 * @param columns Column definitions in display order.
 * @return True if the change to columns was accepted.
 */
bool TableView::SetColumns(std::span<const Column> columns) {
    auto& s = *state_;
    if (s.reading_ || s.submitting_ || columns.size() > DataModel::max_rows_) {
        return false;
    }
    if (std::ranges::equal(columns, s.columns_)) {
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
    const bool          retitle =
        next.size() != s.columns_.size() ||
        !std::ranges::equal(next, s.columns_, {}, &Column::title_, &Column::title_);
    if (retitle || (s.editing_ && !next[s.editing_->column_].editable_)) {
        EndEdit(false);
    }
    s.columns_ = std::move(next);
    s.widths_  = std::move(index);
    if (retitle) {
        s.cache_.clear();
        s.cache_.resize(s.columns_.size());
        s.cached_ = {};
        s.sort_.reset();
        s.frozen_  = std::min(s.frozen_, s.columns_.size());
        s.current_ = s.anchor_ =
            std::min(s.current_, s.columns_.empty() ? 0 : s.columns_.size() - 1);
        s.last_click_.reset();
        ++s.generation_;
        ++s.paste_;
    }
    s.drag_ = State::Drag::NONE;
    s.motion_x_.Cancel();
    Geometry();
    InvalidateAccessibilityTree();
    Invalidate();
    return true;
}

/**
 * @brief Read the columns.
 * @return The current columns.
 */
std::span<const TableView::Column> TableView::GetColumns() const noexcept {
    return state_->columns_;
}

/**
 * @brief Resize one column and refresh the cumulative width index.
 * @param column Zero-based column position.
 * @param width Horizontal extent in the target coordinate space.
 * @return True if the change to column width was accepted.
 */
bool TableView::SetColumnWidth(std::size_t column, float width) {
    auto& s = *state_;
    if (s.reading_ || column >= s.columns_.size() || !ValidWidth(width)) {
        return false;
    }
    if (s.columns_[column].width_ == width) {
        return true;
    }
    const auto anchor = s.visible_.first_column_;
    const auto start  = s.Left(anchor);
    if (!s.widths_.SetRange(column, std::span(&width, 1))) {
        return false;
    }
    s.columns_[column].width_ = width;
    if (column >= s.visible_.frozen_ && column < anchor) {
        s.x_ += s.Left(anchor) - start;
    }
    s.motion_x_.Cancel();
    Geometry();
    InvalidateAccessibilityTree();
    Invalidate();
    return true;
}

/**
 * @brief Keep the requested leading columns fixed during horizontal scrolling.
 * @param count Number of entries in the range.
 * @return True if the change to frozen columns was accepted.
 */
bool TableView::SetFrozenColumns(std::size_t count) {
    auto& s = *state_;
    if (count > s.columns_.size() || s.reading_) {
        return false;
    }
    if (std::exchange(s.frozen_, count) != count) {
        Geometry();
        Invalidate();
        InvalidateAccessibilityTree();
    }
    return true;
}

/**
 * @brief Update the row height.
 * @param height Vertical extent in the target coordinate space.
 * @return True if the change to row height was accepted.
 */
bool TableView::SetRowHeight(float height) {
    auto& s = *state_;
    if (!(height >= 18 && height <= 4096) || s.reading_) {
        return false;
    }
    if (s.row_height_ != height) {
        s.y_          = s.y_ / s.row_height_ * height;
        s.row_height_ = height;
        s.motion_y_.Cancel();
        Geometry();
        Invalidate();
        InvalidateAccessibilityTree();
    }
    return true;
}

/**
 * @brief Update the header height.
 * @param height Vertical extent in the target coordinate space.
 * @return True if the change to header height was accepted.
 */
bool TableView::SetHeaderHeight(float height) {
    auto& s = *state_;
    if (!(height == 0 || (height >= 18 && height <= 4096)) || s.reading_) {
        return false;
    }
    if (std::exchange(s.header_height_, height) != height) {
        Geometry();
        Invalidate();
        InvalidateAccessibilityTree();
    }
    return true;
}

/**
 * @brief Update the editable.
 * @param enabled Editable to apply.
 */
void TableView::SetEditable(bool enabled) {
    auto& s = *state_;
    if (std::exchange(s.editable_, enabled) != enabled) {
        ++s.paste_;
        if (!enabled) {
            EndEdit(false);
        }
    }
}

/**
 * @brief Update the sortable.
 * @param enabled Sortable to apply.
 */
void TableView::SetSortable(bool enabled) {
    auto& s = *state_;
    if (std::exchange(s.sortable_, enabled) != enabled) {
        if (!enabled) {
            s.sort_.reset();
        }
        Invalidate();
    }
}

/**
 * @brief A sort request never reads the entire dataset. The provider supplies the new order.
 * @param column Zero-based column position.
 * @return True if the operation succeeds.
 */
bool TableView::RequestSort(std::size_t column) {
    auto& s = *state_;
    if (!s.sortable_ || column >= s.columns_.size() || s.reading_ ||
        !HasEventSubscriber("sort-requested")) {
        return false;
    }
    if (s.editing_ && !CommitEdit()) {
        return false;
    }
    if (!s.sortable_ || column >= s.columns_.size() || s.submitting_) {
        return false;
    }
    const auto previous = s.sort_;
    s.sort_ = Sort{column, s.sort_ && s.sort_->column_ == column && !s.sort_->descending_};
    Invalidate();
    if (!EmitEvent("sort-requested", static_cast<double>(column))) {
        if (s.sortable_ && (!previous || previous->column_ < s.columns_.size())) {
            s.sort_ = previous;
        }
        return false;
    }
    return true;
}

/**
 * @brief Read the sort.
 * @return The matching value, or no value if unavailable.
 */
std::optional<TableView::Sort> TableView::GetSort() const noexcept {
    return state_->sort_;
}

/**
 * @brief Derive table geometry from column widths and viewport dimensions.
 */
void TableView::State::Compute() {
    const auto   total = Left(columns_.size());
    const double all   = Top(Count());
    const auto   full  = std::max(0.f, height_ - header_height_);
    vertical_          = all > full;
    horizontal_        = total > width_ - (vertical_ ? gutter_ : 0.f);
    vertical_          = all > std::max(0.f, full - (horizontal_ ? gutter_ : 0.f));
    horizontal_        = total > std::max(0.f, width_ - (vertical_ ? gutter_ : 0.f));
    body_              = std::max(0.f, full - (horizontal_ ? gutter_ : 0.f));
    const float avail  = std::max(0.f, width_ - (vertical_ ? gutter_ : 0.f));
    limit_x_           = std::max(0., total - avail);
    limit_y_           = std::max(0., all - body_);
    x_                 = std::clamp(x_, 0., limit_x_);
    y_                 = std::clamp(y_, 0., limit_y_);
    visible_           = {};
    pin_               = 0;
    if (avail <= 0 || columns_.empty()) {
        return;
    }

    /*
     * At narrow widths temporarily release trailing pins. Always leave a
     * usable lane to bring an unpinned column or the editor into view.
     */
    visible_.frozen_ =
        horizontal_ ? std::min(frozen_, widths_.Find(std::max(0.f, avail - min_width_), false))
                    : frozen_;
    pin_                   = static_cast<float>(Left(visible_.frozen_));
    visible_.first_column_ = std::max(visible_.frozen_, widths_.Find(x_ + pin_, false));
    visible_.end_column_   = std::min(columns_.size(), widths_.Find(x_ + avail, true));
    if (body_ > 0) {
        visible_.first_row_ =
            std::min(Count(), static_cast<std::size_t>(std::floor(y_ / row_height_)));
        visible_.end_row_ = static_cast<std::size_t>(
            std::min<double>(Count(), std::ceil((y_ + body_) / row_height_)));
    }
}

/**
 * @brief Resolve the table geometry for the current viewport.
 */
void TableView::Geometry() {
    auto& s   = *state_;
    s.width_  = std::max(0.f, GetBounds().width());
    s.height_ = std::max(0.f, GetBounds().height());
    s.rtl_    = GetWritingDirection() == YGDirectionRTL;
    s.Compute();
    PositionEditor();
}

/**
 * @brief Reconcile dependent geometry with the latest layout bounds.
 */
void TableView::OnLayout() {
    const auto before = state_->visible_;
    Geometry();
    if (before != state_->visible_) {
        InvalidateAccessibilityTree();
    }
}

/**
 * @brief Read the half-open visible row and column ranges.
 * @return Current visible rows and columns.
 */
TableView::Viewport TableView::GetViewport() const noexcept {
    return state_->visible_;
}

/**
 * @brief Read the scroll x.
 * @return The current scroll x.
 */
double TableView::GetScrollX() const noexcept {
    return state_->x_;
}

/**
 * @brief Read the scroll y.
 * @return The current scroll y.
 */
double TableView::GetScrollY() const noexcept {
    return state_->y_;
}

/**
 * @brief Apply scroll offsets within the current content limits.
 * @param x Horizontal coordinate.
 * @param y Vertical coordinate.
 */
void TableView::ScrollTo(double x, double y) {
    if (!std::isfinite(x) || !std::isfinite(y) || state_->reading_) {
        return;
    }
    OnScrollCancelled();
    Offset(x, y);
}

/**
 * @brief Determine the scroll displacement of the table content.
 * @param x Horizontal coordinate.
 * @param y Vertical coordinate.
 */
void TableView::Offset(double x, double y) {
    auto& s = *state_;
    x       = std::clamp(x, 0., s.limit_x_);
    y       = std::clamp(y, 0., s.limit_y_);
    if (s.x_ == x && s.y_ == y) {
        return;
    }
    s.x_ = x;
    s.y_ = y;
    s.hover_.reset();
    s.Compute();
    PositionEditor();
    Invalidate();
    InvalidateAccessibilityTree();
    if (HasEventSubscriber("scroll-changed")) {
        EmitEvent("scroll-changed", s.y_);
    }
}

/**
 * @brief Locate the table column under a local horizontal coordinate.
 * @param px Horizontal position in local coordinates.
 * @return The matching position, or no value if unavailable.
 */
std::optional<std::size_t> TableView::State::ColumnAt(float px) const noexcept {
    auto u = Axis(px);
    if (!(u >= 0 && u < width_ - (vertical_ ? gutter_ : 0.f))) {
        return {};
    }
    const auto column = widths_.Find(u + (u < pin_ ? 0. : x_), false);
    if (column >= columns_.size()) {
        return {};
    }
    return column;
}

/**
 * @brief Resolve a viewport point to a stable row and column.
 * @param point Position to test in the target coordinate space.
 * @return The matching value, or no value if unavailable.
 */
std::optional<TableView::Cell> TableView::CellAt(SkPoint point) const noexcept {
    const auto& s = *state_;
    if (!point.isFinite() || !s.data_ || point.y() < s.header_height_ ||
        point.y() >= s.header_height_ + s.body_) {
        return {};
    }
    auto col = s.ColumnAt(point.x());
    if (!col) {
        return {};
    }
    const auto row =
        static_cast<std::size_t>((s.y_ + (point.y() - s.header_height_)) / s.row_height_);
    if (auto id = s.data_->IdAt(row)) {
        return Cell{*id, *col};
    }
    return {};
}

/**
 * @brief Clipped local cell rectangle. Offscreen or missing cells return null.
 * @param cell Row identity and column position.
 * @return The matching value, or no value if unavailable.
 */
std::optional<SkRect> TableView::GetCellBounds(Cell cell) const noexcept {
    const auto& s = *state_;
    if (!s.data_ || !State::Contains(s.visible_, cell.column_)) {
        return {};
    }
    const auto row = s.data_->IndexOf(cell.id_);
    if (!row || *row < s.visible_.first_row_ || *row >= s.visible_.end_row_) {
        return {};
    }
    auto       left  = s.Edge(cell.column_);
    auto       top   = static_cast<float>(s.Top(*row) - s.y_) + s.header_height_;
    const auto start = cell.column_ < s.visible_.frozen_ ? 0.f : s.pin_;
    auto       rect  = s.Rect(
        std::max(start, left),
        std::max(s.header_height_, top),
        std::min(
            s.width_ - (s.vertical_ ? State::gutter_ : 0.f),
            left + s.columns_[cell.column_].width_),
        std::min(s.header_height_ + s.body_, top + s.row_height_));
    if (rect.isEmpty()) {
        return {};
    }
    return rect;
}

/**
 * @brief Adjust scroll offsets to expose a target cell.
 * @param cell Row identity and column position.
 * @return True if the operation succeeds.
 */
bool TableView::RevealCell(Cell cell) {
    auto& s = *state_;
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    if (s.tree_ && !s.reading_ && s.data_ && cell.column_ < s.columns_.size() &&
        !s.data_->IndexOf(cell.id_)) {
        const auto data = s.data_;
        if (!data->RevealNode(cell.id_) || data != s.data_) {
            return false;
        }
    }
#endif
    if (!s.Valid(cell) || s.reading_) {
        return false;
    }
    const auto row = *s.data_->IndexOf(cell.id_);
    auto       x = s.x_, y = s.y_;
    if (cell.column_ >= s.visible_.frozen_) {
        const auto w     = std::max(0.f, s.width_ - (s.vertical_ ? State::gutter_ : 0.f) - s.pin_);
        const auto left  = s.Left(cell.column_) - s.pin_;
        const auto right = left + s.columns_[cell.column_].width_;
        if (left < x || right - left > w) {
            x = left;
        } else if (right > x + w) {
            x = right - w;
        }
    }
    const auto top = s.Top(row);
    if (top < y || s.row_height_ > s.body_) {
        y = top;
    } else if (top + s.row_height_ > y + s.body_) {
        y = top + s.row_height_ - s.body_;
    }
    ScrollTo(x, y);
    return true;
}

/**
 * @brief Read the current cell.
 * @return The matching value, or no value if unavailable.
 */
std::optional<TableView::Cell> TableView::GetCurrentCell() const noexcept {
    const auto& s = *state_;
    if (!s.data_ || s.current_ >= s.columns_.size()) {
        return {};
    }
    if (auto id = s.data_->Selection().Current()) {
        return Cell{*id, s.current_};
    }
    return {};
}

/**
 * @brief Check whether the table view is cell selected.
 * @param cell Row identity and column position.
 * @return True if the requested cell is in the selection.
 */
bool TableView::IsCellSelected(Cell cell) const noexcept {
    const auto& s = *state_;
    return s.data_ && cell.column_ < s.columns_.size() &&
           cell.column_ >= std::min(s.anchor_, s.current_) &&
           cell.column_ <= std::max(s.anchor_, s.current_) &&
           s.data_->Selection().Contains(cell.id_);
}

/**
 * @brief Move the active cell and optionally extend the selection.
 * @param cell Row identity and column position.
 * @param extend Whether to retain the current selection anchor.
 * @return True if the operation succeeds.
 */
bool TableView::SelectCell(Cell cell, bool extend) {
    auto& s = *state_;
    if (s.reading_ || s.selecting_ || s.submitting_ || !s.Valid(cell) ||
        (s.data_->IsHierarchical() && !s.data_->IsRowEnabled(cell.id_))) {
        return false;
    }
    if (s.editing_ && *s.editing_ != cell && !CommitEdit()) {
        return false;
    }
    const auto data = s.data_;
    if (!s.Valid(cell)) {
        return false;
    }
    const auto old      = GetCurrentCell();
    const auto previous = s.anchor_;
    const auto column   = s.current_;
    if (!extend || !old) {
        s.anchor_ = cell.column_;
    }
    s.current_   = cell.column_;
    s.selecting_ = true;
    const auto selected =
        extend ? data->Selection().Extend(cell.id_) : data->Selection().Select(cell.id_);
    s.selecting_ = false;
    if (s.data_ != data || !s.Valid(cell)) {
        return false;
    }
    if (!selected) {
        s.anchor_  = previous;
        s.current_ = column;
        return false;
    }
    if (old != cell || previous != s.anchor_) {
        ++s.paste_;
        Invalidate();
        InvalidateAccessibilityTree();
        if (HasEventSubscriber("current-cell-changed")) {
            EmitEvent("current-cell-changed", static_cast<double>(cell.column_));
        }
    }
    return s.data_ == data && GetCurrentCell() == cell;
}

/**
 * @brief Update the table after a model change.
 * @param change Description of the committed model change.
 */
void TableView::Changed(const DataModel::Change& change) {
    using Kind = DataModel::Change::Kind;
    auto& s    = *state_;
    auto  data = s.data_;
    ++s.paste_;
    if (s.editing_ && !s.submitting_) {
        const auto row = data->IndexOf(s.editing_->id_);
        if (!row || change.kind_ == Kind::RESET || data->Selection().Current() != s.editing_->id_ ||
            (change.kind_ == Kind::UPDATE && *row >= change.first_ &&
             *row - change.first_ < change.count_)) {
            EndEdit(false);
        }
    }
    if (s.data_ != data) {
        return;
    }
    if (change.kind_ == Kind::UPDATE) {
        s.Forget(change.first_, change.count_);
        InvalidateAccessibilityTree();
        if (change.first_ + change.count_ > s.visible_.first_row_ &&
            change.first_ < s.visible_.end_row_) {
            Invalidate();
        }
        return;
    }
    if (change.kind_ != Kind::SELECTION) {
        ++s.generation_;
        s.drag_ = State::Drag::NONE;
        s.hover_.reset();
        s.last_click_.reset();
        if (change.kind_ == Kind::RESET) {
            s.Forget(0, DataModel::max_rows_);
        }
        if (change.kind_ == Kind::ERASE) {
            s.Forget(0, 0);  // Discard IDs no longer in the model.
        }
        if (change.kind_ != Kind::MOVE) {
            const auto first = static_cast<std::size_t>(s.y_ / s.row_height_);
            if (auto id = change.PreviousId(first)) {
                auto row = data->IndexOf(*id);
                if (!row && data->IsHierarchical() && change.kind_ == Kind::ERASE &&
                    change.first_) {
                    row = change.first_ - 1;
                }
                if (row) {
                    const auto delta = s.Top(*row) - s.Top(first);
                    s.y_ += delta;
                    s.motion_y_.Translate(delta);
                }
            }
        }
        Geometry();
    }
    Invalidate();
    InvalidateAccessibilityTree();
    if (!change.selection_changed_ || s.data_ != data) {
        return;
    }
    if (!s.selecting_) {
        s.anchor_ = s.current_;
    }
    const auto current = data->Selection().Current();
    const auto old     = std::exchange(s.previous_, current);
    if (HasEventSubscriber("selection-set-changed")) {
        EmitEvent("selection-set-changed", static_cast<double>(data->Selection().Count()));
    }
    if (s.data_ == data && current != old && HasEventSubscriber("selection-changed")) {
        EmitEvent("selection-changed", current ? std::to_string(*current) : std::string{});
    }
    if (!s.selecting_ && s.data_ == data && current != old &&
        HasEventSubscriber("current-cell-changed")) {
        EmitEvent("current-cell-changed", static_cast<double>(s.current_));
    }
}

/**
 * @brief Identify the native accessibility role exposed by this control.
 * @return Role reported to the native accessibility bridge.
 */
AccessibilityRole TableView::GetAccessibilityRole() const noexcept {
    return AccessibilityRole::LIST;
}

/**
 * @brief Populate the semantic description consumed by the platform accessibility bridge.
 * @param node Node being processed in the hierarchy.
 */
void TableView::DescribeAccessibility(AccessibilityNode& node) const {
    const auto&       s = *state_;
    AccessibilityList list{.generation_ = s.generation_};
    list.count_         = s.Count();
    list.visible_begin_ = s.visible_.first_row_;
    list.visible_end_   = s.visible_.end_row_;
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    list.outline_ = s.tree_ != nullptr;
#endif
    node.list_ = list;
}

/**
 * @brief Describe a virtual row without requiring a persistent view for it.
 * @param row Zero-based row position.
 * @return The matching value, or no value if unavailable.
 */
std::optional<AccessibilityNode> TableView::DescribeAccessibilityRow(AccessibilityRowId row) const {
    const auto& s    = *state_;
    auto        data = s.data_;
    if (row.generation_ != s.generation_ || row.index_ >= s.Count() || s.columns_.empty() ||
        s.reading_) {
        return {};
    }
    const auto id   = *data->IdAt(row.index_);
    const auto col  = std::min(s.current_, s.columns_.size() - 1);
    auto       name = s.columns_[col].title_ + " · ";
    name += data->TextAt(row.index_, col);
    if (data != s.data_ || row.generation_ != s.generation_) {
        return {};
    }
    const auto        top     = static_cast<float>(s.Top(row.index_) - s.y_) + s.header_height_;
    const bool        enabled = IsEnabled() && data->IsRowEnabled(id);
    AccessibilityNode result{
        .role_ = AccessibilityRole::ROW,
        .bounds_ =
            s.Rect(0, top, s.width_ - (s.vertical_ ? State::gutter_ : 0.f), top + s.row_height_),
        .name_          = std::move(name),
        .value_         = data->Selection().Contains(id),
        .enabled_       = enabled,
        .row_pressable_ = enabled};
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    if (s.tree_) {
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

/**
 * @brief Locate the accessible row under a point in the current viewport.
 * @param point Position to test in the target coordinate space.
 * @return The matching row identity, or no value if unavailable.
 */
std::optional<AccessibilityRowId> TableView::HitTestAccessibilityRow(SkPoint point) const noexcept {
    if (auto cell = CellAt(point)) {
        return AccessibilityRowId{state_->generation_, *state_->data_->IndexOf(cell->id_)};
    }
    return {};
}

/**
 * @brief Forward an accessibility request to the corresponding row.
 * @param row Zero-based row position.
 * @param action Action to perform.
 * @return True if the operation succeeds.
 */
bool TableView::PerformAccessibilityRowAction(AccessibilityRowId row, AccessibilityAction action) {
    const auto& s = *state_;
    if (!IsEnabled() || row.generation_ != s.generation_ || row.index_ >= s.Count() ||
        s.columns_.empty()) {
        return false;
    }
    Cell cell{*s.data_->IdAt(row.index_), s.current_};
    if (action == AccessibilityAction::SCROLL_TO_VISIBLE) {
        return RevealCell(cell);
    }
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    if (s.tree_ &&
        (action == AccessibilityAction::EXPAND || action == AccessibilityAction::COLLAPSE)) {
        return s.tree_->SetExpanded(cell.id_, action == AccessibilityAction::EXPAND);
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
