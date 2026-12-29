/**
 * @file table-edit.cc
 * @brief Coordinate cell editing, clipboard transfers and validation of table changes.
 */

#include "table-impl.h"

#include "../../../backend/unicode.h"
#include "common/strings/utf8.h"
#include "../../base/element-host.h"

#include <cstdio>

namespace XOS::UI {

/**
 * @brief Text field attached to the table only while a cell is being edited.
 */
class TableView::Editor final : public TextField {
public:

    /**
     * @brief Initialize the editor with the supplied owner.
     * @param owner Owner associated with the operation.
     */
    explicit Editor(std::weak_ptr<Element> owner) : owner_(std::move(owner)) {
    }

    /**
     * @brief Begin the operation using the current control state.
     * @param value New property value.
     * @return True if the operation succeeds.
     */
    bool Start(std::string_view value) {
        auto       text   = Detail::ToUtf16(value);
        const auto length = text.size();

        /*
         * Reset undo and composition even when adjacent cells have identical values.
         */
        if (!Detail::EqualsUtf8(text, value) || !SetCommittedText(std::move(text))) {
            return false;
        }
        SetSelection(0, length);
        return true;
    }

private:

    /**
     * @brief Parent object responsible for this instance and its lifecycle.
     */
    std::weak_ptr<Element> owner_;

    /**
     * @brief Route text editing commands from the native input system.
     * @param event Input or control event being dispatched.
     * @return True if the input was consumed.
     */
    bool OnTextInput(const TextInputEvent& event) override {
        if (event.type_ == TextInputEvent::Type::COMMAND && !HasMarkedText()) {
            if (auto owner = owner_.lock()) {
                auto& table = static_cast<TableView&>(*owner);
                if (event.command_ == TextCommand::ESCAPE) {
                    table.CancelEdit();
                    return true;
                }
                if (event.command_ == TextCommand::ENTER) {
                    table.CommitEdit();
                    return true;
                }
            }
        }
        return TextField::OnTextInput(event);
    }

    /**
     * @brief Update keyboard interaction and appearance after a focus change.
     * @param focused Whether the element has keyboard focus.
     */
    void OnFocusChanged(bool focused) override {
        TextField::OnFocusChanged(focused);
        if (focused || !IsVisible()) {
            return;
        }
        if (auto owner = owner_.lock()) {
            auto& table = static_cast<TableView&>(*owner);
            if (!table.IsEditing()) {
                return;
            }
            if (table.GetElementHost() && table.IsEnabled() && table.IsVisible()) {
                table.SubmitEdit(false);
            } else {
                table.EndEdit(false);
            }
        }
    }
};

/**
 * @brief Check whether the table view is editing.
 * @return True when the table view is editing.
 */
bool TableView::IsEditing() const noexcept {
    return state_->editing_.has_value();
}

/**
 * @brief Read the diagnostic from the latest rejected cell edit.
 * @return The current edit error.
 */
std::string_view TableView::GetEditError() const noexcept {
    return state_->error_;
}

/**
 * @brief Preserve the edit failure for display to the user.
 * @param message User-visible message text.
 * @return True if the operation succeeds.
 */
bool TableView::Reject(std::string message) {
    auto& s  = *state_;
    s.error_ = std::move(message);
    if (HasEventSubscriber("edit-rejected")) {
        EmitEvent("edit-rejected", s.error_);
    }
    return false;
}

/**
 * @brief Fit the active editor to its cell after scrolling or resizing.
 */
void TableView::PositionEditor() {
    auto& s = *state_;
    if (!s.editing_) {
        return;
    }
    auto rect = GetCellBounds(*s.editing_);
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    if (rect && s.tree_ && !s.editing_->column_) {
        if (auto node = s.data_->GetNode(s.editing_->id_)) {
            const float inset = s.TreeTextStart(*node) - 5;
            if (s.rtl_) {
                rect->fRight = std::min(rect->right(), s.Axis(inset));
            } else {
                rect->fLeft = std::max(rect->left(), inset);
            }
        }
    }
#endif
    if (!rect || rect->height() < 16 || rect->width() < 24) {
        /*
         * Resizing or scrolling past the cell must not discard a draft.
         */
        const auto host    = GetElementHost();
        const bool focused = host && host->GetFocusedElement() == s.editor_;
        s.editor_->SetVisible(false);
        if (focused) {
            RequestFocus();
        }
        return;
    }
    auto& editor = *s.editor_;
    editor.SetVisible(true);
    editor.EditLayout([&](YGNodeRef node) {
        YGNodeStyleSetPositionType(node, YGPositionTypeAbsolute);
        YGNodeStyleSetPosition(node, YGEdgeLeft, rect->left());
        YGNodeStyleSetPosition(node, YGEdgeTop, rect->top());
        YGNodeStyleSetWidth(node, rect->width());
        YGNodeStyleSetHeight(node, rect->height());
    });
    editor.SetBackground(s.colors_.header_);
    static_cast<void>(editor.SetFontSize(s.font_size_));
    const auto color = [&](std::string_view name, SkColor ink) {
        char value[10];
        std::snprintf(value, sizeof(value), "#%08X", static_cast<unsigned>(ink));
        editor.SetAttribute(name, value);
    };
    color("text-color", s.colors_.ink_);
    color("selection-color", s.colors_.highlight_);
    color("accent-color", s.colors_.accent_);
    color("caret-color", s.colors_.accent_);
    color("outline-color", s.colors_.accent_);
}

/**
 * @brief Open the cell editor using the provider's current value.
 * @return True if the operation succeeds.
 */
bool TableView::BeginEdit() {
    auto&      s    = *state_;
    const auto cell = GetCurrentCell();
    if (!cell || s.reading_ || s.submitting_ || !IsEnabled() || !s.editable_ ||
        !s.columns_[cell->column_].editable_ || !s.data_->IsEditable() ||
        !s.data_->IsRowEnabled(cell->id_)) {
        return false;
    }
    if (s.editing_) {
        if (s.editing_ != cell || !RevealCell(*cell) || s.editing_ != cell) {
            return false;
        }
        return s.editor_->IsVisible() && s.editor_->RequestFocus();
    }
    auto data = s.data_;
    if (!RevealCell(*cell) || s.data_ != data || GetCurrentCell() != cell ||
        !GetCellBounds(*cell)) {
        return false;
    }
    if (!s.editor_ || s.editor_->GetParent() != this) {
        auto editor = std::make_shared<Editor>(weak_from_this());
        editor->SetVisible(false);
        if (!AddChild(editor)) {
            return false;
        }
        s.editor_ = std::move(editor);
    }
    const auto value = data->TextAt(*data->IndexOf(cell->id_), cell->column_);
    if (s.data_ != data || GetCurrentCell() != cell || !s.editable_) {
        return false;
    }
    if (!s.editor_->Start(value)) {
        return Reject("Cannot open this value in the cell editor");
    }
    s.editor_->SetAttribute("accessibility-label", s.columns_[cell->column_].title_);
    s.editing_ = cell;
    s.error_.clear();
    ++s.paste_;
    PositionEditor();
    if (!s.editing_ || !s.editor_->IsVisible()) {
        EndEdit(false);
        return false;
    }
    s.editor_->RequestFocus();
    Invalidate();
    return s.editing_ == cell;
}

/**
 * @brief Close the cell editor and restore table interaction.
 * @param focus Focus.
 */
void TableView::EndEdit(bool focus) {
    auto& s = *state_;
    if (!s.editing_) {
        return;
    }
    s.editing_.reset();
    ++s.paste_;
    s.editor_->SetVisible(false);
    if (focus) {
        RequestFocus();
    }
    Invalidate();
}

/**
 * @brief Discard the pending cell change and close the editor.
 */
void TableView::CancelEdit() {
    if (state_->submitting_) {
        return;
    }
    state_->error_.clear();
    EndEdit(true);
}

/**
 * @brief Validate the active editor value before updating the model.
 * @return True if the operation succeeds.
 */
bool TableView::CommitEdit() {
    return SubmitEdit(true);
}

/**
 * @brief Submit a pending value to the editable column provider.
 * @param focus Focus.
 * @return True if the operation succeeds.
 */
bool TableView::SubmitEdit(bool focus) {
    auto& s = *state_;
    if (!s.editing_ || s.reading_ || s.submitting_ || s.editor_->HasMarkedText()) {
        return false;
    }
    const auto                cell = *s.editing_;
    const DataModel::CellEdit edit{cell.id_, cell.column_, s.editor_->GetText()};
    auto                      data = s.data_;
    std::string               error;
    bool                      ok = false;
    {
        s.submitting_ = true;
        const Common::ScopeExit done([&]() noexcept { s.submitting_ = false; });
        ok = data->EditCells(std::span(&edit, 1), error);
    }
    if (!ok) {
        if (focus && s.editing_ && s.editor_->IsVisible()) {
            s.editor_->RequestFocus();
        }
        return Reject(std::move(error));
    }
    s.error_.clear();
    EndEdit(focus);
    EmitEvent("cell-edited", static_cast<double>(cell.column_));
    return true;
}

/**
 * @brief TSV for an explicit transfer. No system clipboard access.
 * @return The matching value, or no value if unavailable.
 */
std::optional<std::string> TableView::CopySelection() const {
    auto& s    = *state_;
    auto  data = s.data_;
    if (!GetCurrentCell() || s.reading_) {
        return {};
    }
    const auto lo = std::min(s.anchor_, s.current_), hi = std::max(s.anchor_, s.current_);
    if (data->Selection().Count() > State::max_transfer_cells_ / (hi - lo + 1)) {
        return {};
    }
    std::string result;
    bool        ok = true, first = true;
    s.reading_ = true;
    const Common::ScopeExit done([&]() noexcept { s.reading_ = false; });
    data->Selection().Visit([&](RowId id) {
        const auto row = *data->IndexOf(id);
        if (!first) {
            result += '\n';
        }
        first = false;
        for (auto c = lo; c <= hi; ++c) {
            if (c > lo) {
                result += '\t';
            }
            auto value = data->TextAt(row, c);
            if (result.size() > State::max_transfer_bytes_ ||
                value.size() > State::max_transfer_bytes_ - result.size()) {
                return ok = false;
            }
            if (value.find_first_of("\t\r\n\"") == std::string::npos && !value.empty()) {
                result += value;
                continue;
            }
            const auto extra = 2 + std::count(value.begin(), value.end(), '"');
            if (value.size() + extra > State::max_transfer_bytes_ - result.size()) {
                return ok = false;
            }
            result += '"';
            for (char ch : value) {
                if (ch == '"') {
                    result += '"';
                }
                result += ch;
            }
            result += '"';
        }
        return true;
    });
    if (!ok) {
        return {};
    }
    return result;
}

/**
 * @brief Build a clipboard snapshot without changing the selected cells.
 * @return The matching value, or no value if unavailable.
 */
std::optional<std::u16string> TableView::ReadOnlyClipboardSelection() const {
    if (auto text = CopySelection()) {
        return Detail::ToUtf16(*text);
    }
    return {};
}

/**
 * @brief Request clipboard text for the current editing target.
 * @return True if the operation succeeds.
 */
bool TableView::RequestPaste() {
    auto& s      = *state_;
    auto  host   = GetElementHost();
    auto  window = host ? host->GetWindow() : nullptr;
    if (!window || !s.editable_ || !GetCurrentCell() || !s.data_->IsEditable()) {
        return false;
    }
    return window->RequestClipboardText(
        [weak = weak_from_this(), request = ++s.paste_, revision = s.data_->Revision()](
            std::optional<std::u16string> text) {
            auto owner = weak.lock();
            if (!owner || !text || text->empty()) {
                return;
            }
            auto&       table  = static_cast<TableView&>(*owner);
            const auto& s      = *table.state_;
            auto        host   = table.GetElementHost();
            auto        window = host ? host->GetWindow() : nullptr;
            if (!window || window->IsClosed() || window->IsInputBlocked() ||
                host->GetFocusedElement() != owner || !s.focus_ || s.paste_ != request ||
                !s.data_ || s.data_->Revision() != revision || !table.IsVisible() ||
                !table.IsEnabled()) {
                return;
            }
            if (text->size() > State::max_transfer_bytes_ || !Detail::IsWellFormedUtf16(*text)) {
                table.Reject("Invalid or oversized clipboard text");
                return;
            }
            table.Paste(Detail::ToUtf8(*text));
        });
}

/**
 * @brief Apply clipboard text starting at the current cell.
 * @param text Text supplied by the caller.
 * @return True if the operation succeeds.
 */
bool TableView::Paste(std::string_view text) {
    auto&      s    = *state_;
    const auto cell = GetCurrentCell();
    if (!cell || s.reading_ || s.submitting_ || s.editing_ || !IsEnabled()) {
        return false;
    }
    ++s.paste_;
    if (!s.editable_ || !s.data_->IsEditable()) {
        return Reject("Table is read only");
    }
    if (text.size() > State::max_transfer_bytes_) {
        return Reject("Paste exceeds 8 MiB");
    }
    if (!Common::IsValidUtf8(text) || text.find('\0') != text.npos) {
        return Reject("Invalid UTF-8 text");
    }
    auto                             data = s.data_;
    auto                             row  = *data->IndexOf(cell->id_);
    auto                             col  = cell->column_;
    std::vector<DataModel::CellEdit> batch;
    std::optional<std::size_t>       end;
    std::size_t                      i = 0;

    /*
     * Validate the entire rectangle before giving the provider a single batch.
     */
    for (;;) {
        if (batch.size() >= State::max_transfer_cells_) {
            return Reject("Paste exceeds 100000 cells");
        }
        if (row >= s.Count() || col >= s.columns_.size()) {
            return Reject("Paste extends outside the table");
        }
        if (!s.columns_[col].editable_) {
            return Reject("Column is read only");
        }
        std::string field;
        if (i < text.size() && text[i] == '"') {
            ++i;
            for (;;) {
                if (i == text.size()) {
                    return Reject("Unterminated quoted field");
                }
                const char ch = text[i++];
                if (ch == '"') {
                    if (i == text.size() || text[i] != '"') {
                        break;
                    }
                    ++i;
                }
                field += ch;
            }
        } else {
            const auto start = i;
            i                = std::min(text.size(), text.find_first_of("\r\n\t", i));
            field            = text.substr(start, i - start);
        }
        batch.push_back({*data->IdAt(row), col++, std::move(field)});
        if (i < text.size() && text[i] == '\t') {
            ++i;
            continue;
        }
        if (end && col != *end) {
            return Reject("Pasted rows have different widths");
        }
        end = col;
        if (i == text.size()) {
            break;
        }
        if (text[i] != '\n' && text[i] != '\r') {
            return Reject("Unexpected character after a quoted field");
        }
        if (text[i++] == '\r' && i < text.size() && text[i] == '\n') {
            ++i;
        }
        if (i == text.size()) {
            break;
        }
        ++row;
        col = cell->column_;
    }
    std::string error;
    bool        ok = false;
    {
        s.submitting_ = true;
        const Common::ScopeExit done([&]() noexcept { s.submitting_ = false; });
        ok = data->EditCells(batch, error);
    }
    if (!ok) {
        return Reject(std::move(error));
    }
    s.error_.clear();
    EmitEvent("cells-pasted", static_cast<double>(batch.size()));
    return true;
}
}
