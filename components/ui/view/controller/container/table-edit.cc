#include "table-impl.h"

#include "backend/unicode.h"
#include "common/strings/utf8.h"
#include "view/base/element-host.h"

#include <cstdio>

namespace XOS::UI {

class TableView::Editor final : public TextField {
public:

    explicit Editor(std::weak_ptr<Element> owner) : owner_(std::move(owner)) {
    }

    bool Start(std::string_view value) {
        auto       text   = Detail::ToUtf16(value);
        const auto length = text.size();
        // Reset undo and composition even when adjacent cells have identical values.
        if (!Detail::EqualsUtf8(text, value) || !SetCommittedText(std::move(text))) {
            return false;
        }
        SetSelection(0, length);
        return true;
    }

private:

    std::weak_ptr<Element> owner_;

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

bool TableView::IsEditing() const noexcept {
    return state_->editing.has_value();
}

std::string_view TableView::GetEditError() const noexcept {
    return state_->error;
}

bool TableView::Reject(std::string message) {
    auto& s = *state_;
    s.error = std::move(message);
    if (HasEventSubscriber("edit-rejected")) {
        EmitEvent("edit-rejected", s.error);
    }
    return false;
}

void TableView::PositionEditor() {
    auto& s = *state_;
    if (!s.editing) {
        return;
    }
    auto rect = GetCellBounds(*s.editing);
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
    if (rect && s.tree && !s.editing->column_) {
        if (auto node = s.data->GetNode(s.editing->id_)) {
            const float inset = s.TreeTextStart(*node) - 5;
            if (s.rtl) {
                rect->fRight = std::min(rect->right(), s.Axis(inset));
            } else {
                rect->fLeft = std::max(rect->left(), inset);
            }
        }
    }
#endif
    if (!rect || rect->height() < 16 || rect->width() < 24) {
        // Resizing or scrolling past the cell must not discard a draft.
        const auto host    = GetElementHost();
        const bool focused = host && host->GetFocusedElement() == s.editor;
        s.editor->SetVisible(false);
        if (focused) {
            RequestFocus();
        }
        return;
    }
    auto& editor = *s.editor;
    editor.SetVisible(true);
    editor.EditLayout([&](YGNodeRef node) {
        YGNodeStyleSetPositionType(node, YGPositionTypeAbsolute);
        YGNodeStyleSetPosition(node, YGEdgeLeft, rect->left());
        YGNodeStyleSetPosition(node, YGEdgeTop, rect->top());
        YGNodeStyleSetWidth(node, rect->width());
        YGNodeStyleSetHeight(node, rect->height());
    });
    editor.SetBackground(s.colors.header);
    static_cast<void>(editor.SetFontSize(s.font_size));
    const auto color = [&](std::string_view name, SkColor ink) {
        char value[10];
        std::snprintf(value, sizeof(value), "#%08X", static_cast<unsigned>(ink));
        editor.SetAttribute(name, value);
    };
    color("text-color", s.colors.ink);
    color("selection-color", s.colors.highlight);
    color("accent-color", s.colors.accent);
    color("caret-color", s.colors.accent);
    color("outline-color", s.colors.accent);
}

bool TableView::BeginEdit() {
    auto&      s    = *state_;
    const auto cell = GetCurrentCell();
    if (!cell || s.reading || s.submitting || !IsEnabled() || !s.editable ||
        !s.columns[cell->column_].editable_ || !s.data->IsEditable() ||
        !s.data->IsRowEnabled(cell->id_)) {
        return false;
    }
    if (s.editing) {
        if (s.editing != cell || !RevealCell(*cell) || s.editing != cell) {
            return false;
        }
        return s.editor->IsVisible() && s.editor->RequestFocus();
    }
    auto data = s.data;
    if (!RevealCell(*cell) || s.data != data || GetCurrentCell() != cell || !GetCellBounds(*cell)) {
        return false;
    }
    if (!s.editor || s.editor->GetParent() != this) {
        auto editor = std::make_shared<Editor>(weak_from_this());
        editor->SetVisible(false);
        if (!AddChild(editor)) {
            return false;
        }
        s.editor = std::move(editor);
    }
    const auto value = data->TextAt(*data->IndexOf(cell->id_), cell->column_);
    if (s.data != data || GetCurrentCell() != cell || !s.editable) {
        return false;
    }
    if (!s.editor->Start(value)) {
        return Reject("Cannot open this value in the cell editor");
    }
    s.editor->SetAttribute("accessibility-label", s.columns[cell->column_].title_);
    s.editing = cell;
    s.error.clear();
    ++s.paste;
    PositionEditor();
    if (!s.editing || !s.editor->IsVisible()) {
        EndEdit(false);
        return false;
    }
    s.editor->RequestFocus();
    Invalidate();
    return s.editing == cell;
}

void TableView::EndEdit(bool focus) {
    auto& s = *state_;
    if (!s.editing) {
        return;
    }
    s.editing.reset();
    ++s.paste;
    s.editor->SetVisible(false);
    if (focus) {
        RequestFocus();
    }
    Invalidate();
}

void TableView::CancelEdit() {
    if (state_->submitting) {
        return;
    }
    state_->error.clear();
    EndEdit(true);
}

bool TableView::CommitEdit() {
    return SubmitEdit(true);
}

bool TableView::SubmitEdit(bool focus) {
    auto& s = *state_;
    if (!s.editing || s.reading || s.submitting || s.editor->HasMarkedText()) {
        return false;
    }
    const auto                cell = *s.editing;
    const DataModel::CellEdit edit{cell.id_, cell.column_, s.editor->GetText()};
    auto                      data = s.data;
    std::string               error;
    bool                      ok = false;
    {
        s.submitting = true;
        const Common::ScopeExit done([&]() noexcept { s.submitting = false; });
        ok = data->EditCells(std::span(&edit, 1), error);
    }
    if (!ok) {
        if (focus && s.editing && s.editor->IsVisible()) {
            s.editor->RequestFocus();
        }
        return Reject(std::move(error));
    }
    s.error.clear();
    EndEdit(focus);
    EmitEvent("cell-edited", static_cast<double>(cell.column_));
    return true;
}

std::optional<std::string> TableView::CopySelection() const {
    auto& s    = *state_;
    auto  data = s.data;
    if (!GetCurrentCell() || s.reading) {
        return {};
    }
    const auto lo = std::min(s.anchor, s.current), hi = std::max(s.anchor, s.current);
    if (data->Selection().Count() > State::max_transfer_cells / (hi - lo + 1)) {
        return {};
    }
    std::string result;
    bool        ok = true, first = true;
    s.reading = true;
    const Common::ScopeExit done([&]() noexcept { s.reading = false; });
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
            if (result.size() > State::max_transfer_bytes ||
                value.size() > State::max_transfer_bytes - result.size()) {
                return ok = false;
            }
            if (value.find_first_of("\t\r\n\"") == std::string::npos && !value.empty()) {
                result += value;
                continue;
            }
            const auto extra = 2 + std::count(value.begin(), value.end(), '"');
            if (value.size() + extra > State::max_transfer_bytes - result.size()) {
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

std::optional<std::u16string> TableView::ReadOnlyClipboardSelection() const {
    if (auto text = CopySelection()) {
        return Detail::ToUtf16(*text);
    }
    return {};
}

bool TableView::RequestPaste() {
    auto& s      = *state_;
    auto  host   = GetElementHost();
    auto  window = host ? host->GetWindow() : nullptr;
    if (!window || !s.editable || !GetCurrentCell() || !s.data->IsEditable()) {
        return false;
    }
    return window->RequestClipboardText(
        [weak = weak_from_this(), request = ++s.paste, revision = s.data->Revision()](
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
                host->GetFocusedElement() != owner || !s.focus || s.paste != request || !s.data ||
                s.data->Revision() != revision || !table.IsVisible() || !table.IsEnabled()) {
                return;
            }
            if (text->size() > State::max_transfer_bytes || !Detail::IsWellFormedUtf16(*text)) {
                table.Reject("Invalid or oversized clipboard text");
                return;
            }
            table.Paste(Detail::ToUtf8(*text));
        });
}

bool TableView::Paste(std::string_view text) {
    auto&      s    = *state_;
    const auto cell = GetCurrentCell();
    if (!cell || s.reading || s.submitting || s.editing || !IsEnabled()) {
        return false;
    }
    ++s.paste;
    if (!s.editable || !s.data->IsEditable()) {
        return Reject("Table is read only");
    }
    if (text.size() > State::max_transfer_bytes) {
        return Reject("Paste exceeds 8 MiB");
    }
    if (!Common::IsValidUtf8(text) || text.find('\0') != text.npos) {
        return Reject("Invalid UTF-8 text");
    }
    auto                             data = s.data;
    auto                             row  = *data->IndexOf(cell->id_);
    auto                             col  = cell->column_;
    std::vector<DataModel::CellEdit> batch;
    std::optional<std::size_t>       end;
    std::size_t                      i = 0;
    // Validate the entire rectangle before giving the provider a single batch.
    for (;;) {
        if (batch.size() >= State::max_transfer_cells) {
            return Reject("Paste exceeds 100000 cells");
        }
        if (row >= s.Count() || col >= s.columns.size()) {
            return Reject("Paste extends outside the table");
        }
        if (!s.columns[col].editable_) {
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
        s.submitting = true;
        const Common::ScopeExit done([&]() noexcept { s.submitting = false; });
        ok = data->EditCells(batch, error);
    }
    if (!ok) {
        return Reject(std::move(error));
    }
    s.error.clear();
    EmitEvent("cells-pasted", static_cast<double>(batch.size()));
    return true;
}
}
