/**
 * @file input.cc
 * @brief Desktop selection, keyboard traversal and IME-aware in-place editing.
 */
#include "v.h"
#include "components/ui/backend/key-event.h"
#include "../scene-cell/v.h"
#include <algorithm>

namespace XOS::Sr3d::Detail {

void SceneTreeView::Select(int index, bool extend, bool toggle) {
    if (index < 0 || index >= int(visible_.size())) {
        return;
    }
    const auto& row  = RowAt(index);
    const auto& node = row.entry_;
    if (row.helper_) {
        if (model_.environment_ ? !row.selected_ : !selection_.empty()) {
            send_(Command::PART, model_.environment_ ? 2 : 1);
        }
        return;
    }
    if (!model_.selectable_) {
        if (node.kind_ == SceneKind::FOLDER) {
            Action(index, Kind::EXPAND);
        } else if (
            node.kind_ == SceneKind::OBJECT && !row.excluded_ &&
            (!row.selected_ || model_.render_)) {
            /*
             * A sampler can read the active material. Re-selecting the edit or sculpt
             * target has no effect and would remount its inspector mid-gesture.
             */
            send_(Command::PART, node.index_ == 0 ? 0 : node.index_ + 2);
        }
        return;
    }
    auto      ids   = toggle ? selection_ : std::set<SceneId>{};
    const int start = extend ? Locate(anchor_) : -1;
    if (start >= 0) {
        for (int i = std::min(index, start); i <= std::max(index, start); ++i) {
            const auto& hit = RowAt(i);
            if (!hit.helper_ && !hit.excluded_) {
                ids.insert(hit.entry_.id_);
            }
        }
    } else {
        anchor_ = node.id_;
        if (!toggle || !ids.erase(node.id_)) {
            ids.insert(node.id_);
        }
    }
    cursor_            = node.id_;
    const bool changed = selection_ != ids || model_.active_ != cursor_;
    const auto top     = index * kSceneRowHeight - list_->GetScrollOffset();
    if (changed || top < 0 || top + kSceneRowHeight > GetBounds().height()) {
        Reveal(cursor_);
    }
    if (changed) {
        refocus_ = events_->TryPost(SceneRequest{Kind::SELECT, node.id_, std::move(ids)});
    }
}

bool SceneTreeView::OnContextMenu(SkPoint point) {
    Commit(true);
    previous_ = 0;
    RequestFocus();
    OpenMenu(Hit(point.y()), point);
    return true;
}

bool SceneTreeView::OnPointer(const UI::PointerEvent& event) {
    using Type = UI::PointerEvent::Type;
    if (event.type_ == Type::SCROLL) {
        FinishFold();
        scrolling_ = false;
        if (editing_) {
            Commit(true);
        }
        return false;
    }
    point_ = {event.x_, event.y_};
    int i  = Hit(point_.y());
    if (event.type_ == Type::CONTEXT_MENU ||
        (event.type_ == Type::DOWN && event.button_ == UI::PointerEvent::Button::SECONDARY)) {
        return OnContextMenu(point_);
    }
    if (event.type_ == Type::DOWN) {
        if (event.button_ != UI::PointerEvent::Button::PRIMARY) {
            return false;
        }
        if (fold_ && fold_->strip_ && !fold_->opening_ &&
            point_.y() + list_->GetScrollOffset() >= fold_->first_ * kSceneRowHeight && i < 0) {
            return true;
        }
        scrolling_ = false;
        pending_   = 0;
        RequestFocus();
        if (i < 0) {
            if (model_.selectable_ && (!selection_.empty() || model_.environment_)) {
                static_cast<void>(events_->TryPost(SceneRequest{Kind::SELECT}));
            }
            return true;
        }
        const auto& row = RowAt(i);
        if (row.helper_) {
            Select(i, false, false);
            return true;
        }
        if (row.excluded_) {
            return true;
        }
        down_    = point_;
        pressed_ = row.entry_.id_;
        extend_  = event.extend_selection_;
        toggle_  = event.toggle_selection_ || event.control_;
        return true;
    }
    if (!pressed_) {
        return false;
    }
    if (event.type_ == Type::CANCEL) {
        StopDrag(false);
        return true;
    }
    if (event.type_ == Type::MOVE) {
        if (!dragging_ && model_.editable_ && SkPoint::Distance(down_, point_) >= 4) {
            BeginDrag();
        }
        if (dragging_) {
            Track();
        }
    }
    if (event.type_ == Type::UP) {
        if (dragging_) {
            Track();
            StopDrag(true);
            return true;
        }
        const auto id = std::exchange(pressed_, 0);
        if (i < 0 || RowAt(i).entry_.id_ != id) {
            return true;
        }
        const auto now   = Clock::now();
        const bool twice = previous_ == id && now - click_ < std::chrono::milliseconds(420);
        previous_        = !extend_ && !toggle_ && !twice ? id : 0;
        click_           = now;
        if (twice && model_.selectable_) {
            Reveal(id, true);
            ScrollPending();
        } else {
            Select(i, extend_, toggle_);
        }
    }
    return true;
}

/** @brief Translate platform navigation commands without intercepting text in the rename field. */
bool SceneTreeView::OnTextInput(const UI::TextInputEvent& event) {
    if (event.type_ != UI::TextInputEvent::Type::COMMAND) {
        return false;
    }
    using Command = UI::TextCommand;
    UI::KeyEvent key{.pressed_ = true, .shift_ = event.extend_};
    switch (event.command_) {
    case Command::COPY:  key.symbol_ = 'c'; key.control_ = true; break;
    case Command::PASTE: key.symbol_ = 'v'; key.control_ = true; break;
    case Command::LEFT:           key.symbol_ = 0xff51; break;
    case Command::RIGHT:          key.symbol_ = 0xff53; break;
    case Command::UP:             key.symbol_ = 0xff52; break;
    case Command::DOWN:           key.symbol_ = 0xff54; break;
    case Command::HOME:           key.symbol_ = 0xff50; break;
    case Command::END:            key.symbol_ = 0xff57; break;
    case Command::ACTIVATE:       key.symbol_ = ' '; break;
    case Command::ENTER:          key.symbol_ = 13; break;
    case Command::ESCAPE:         key.symbol_ = 27; break;
    case Command::BACKSPACE:
    case Command::DELETE_FORWARD: key.symbol_ = 0xffff; break;
    default:                      return false;
    }
    return OnKeyInput(key);
}

bool SceneTreeView::OnKeyInput(const UI::KeyEvent& key) {
    if (editing_ || !key.pressed_ || !model_.selectable_) {
        return false;
    }
    FinishFold();
    const auto symbol = key.symbol_ == 0xf729 ? 0xff50u : key.symbol_;
    if (symbol == 27 || symbol == 0xff1b) {
        if (dragging_) {
            StopDrag(false);
        } else {
            static_cast<void>(events_->TryPost(SceneRequest{Kind::SELECT}));
        }
        return true;
    }
    if (dragging_) {
        return true;
    }
    const bool modified = key.super_ || key.control_;
    if (modified && model_.editable_ && !key.alt_) {
        if ((symbol == 'c' || symbol == 'C') && !selection_.empty()) {
            return events_->TryPost(SceneRequest{Kind::COPY, 0, selection_});
        }
        if (symbol == 'v' || symbol == 'V') {
            const auto at = selection_.size() == 1 ? *selection_.begin() : 0;
            return events_->TryPost(SceneRequest{Kind::PASTE, at});
        }
    }
    if (modified && (symbol == 'a' || symbol == 'A')) {
        std::set<SceneId> ids;
        for (const auto i : visible_) {
            const auto& item = std::as_const(model_.rows_)[i];
            if (!item.helper_ && !item.excluded_ && item.entry_.kind_ != SceneKind::FOLDER) {
                ids.insert(item.entry_.id_);
            }
        }
        refocus_ = true;
        static_cast<void>(events_->TryPost(SceneRequest{Kind::SELECT, 0, std::move(ids)}));
        return true;
    }
    if (modified || key.alt_) {
        return false;
    }
    if (model_.editable_ &&
        (symbol == 0xffff || symbol == 0xff08 || symbol == 8 || symbol == 127)) {
        refocus_ = true;
        static_cast<void>(events_->TryPost(SceneRequest{Kind::REMOVE, 0, selection_}));
        return true;
    }
    int last = int(visible_.size()) - 1;
    if (last >= 0 && RowAt(last).helper_ && !model_.environment_) {
        --last;
    }
    if (last < 0) {
        return false;
    }
    int i = Locate(cursor_);
    if (i < 0) {
        i = Locate(model_.active_);
    }
    if (symbol == 0xff52 || symbol == 0xff54 || symbol == 0xff50 || symbol == 0xff57) {
        const int dest = symbol == 0xff50   ? 0
                         : symbol == 0xff57 ? last
                                            : std::clamp(i + (symbol == 0xff52 ? -1 : 1), 0, last);
        Select(dest, key.shift_, false);
        return true;
    }
    if (i < 0 || RowAt(i).helper_) {
        return false;
    }
    const auto& node = RowAt(i).entry_;
    if (symbol == 0xffbf || symbol == 13 || symbol == 0xff0d) {
        Reveal(node.id_, true);
        ScrollPending();
        return true;
    }
    if (symbol == ' ') {
        refocus_ = true;
        Action(i, Kind::VISIBILITY);
        return true;
    }
    if (symbol == 0xff51 || symbol == 0xff53) {
        const bool right = symbol == 0xff53;
        if (RowAt(i).expandable_ && right != node.expanded_) {
            refocus_ = true;
            Action(i, Kind::EXPAND);
        } else if (right && i < last && RowAt(i + 1).entry_.depth_ > node.depth_) {
            Select(i + 1, false, false);
        } else if (!right && node.depth_) {
            while (--i >= 0 && RowAt(i).entry_.depth_ >= node.depth_) {
            }
            Select(i, false, false);
        }
        return true;
    }
    return false;
}

void SceneTreeView::Edit(int i) {
    if (editor_ || !model_.selectable_ || RowAt(i).helper_) {
        return;
    }
    const auto& row   = RowAt(i);
    const float x     = SceneBranch::Body(row.entry_.depth_, width_) + SceneBranch::kCaption - 5;
    const float top   = i * kSceneRowHeight - float(list_->GetScrollOffset()) + 1;
    auto        field = Build::Input(Translate("@sceneRename"))
                     .Id("scene-editor")
                     .Attr("position", "absolute")
                     .Attr("left", x)
                     .Attr("top", top)
                     .Attr("text-color", Tone("#ffffff", "#212733"))
                     .Attr("accent-color", Tone("#69a8ff", "#155eb4"))
                     .Attr("outline-width", .5f)
                     .Attr("border-width", 0)
                     .Attr("max-length", 4096)
                     .Radius(5)
                     .FontSize(kBodySize)
                     .PaddingHorizontal(5)
                     .Background(Tone("#141416", "#ffffff"))
                     .Attr("focus-background", Tone("#141416", "#ffffff"))
                     .Width(std::max(40.f, width_ - x - 14))
                     .Height(kSceneRowHeight - 2);
    std::string error;
    editor_ = std::dynamic_pointer_cast<UI::TextField>(UI::BuildLayout(field, {}, error));
    if (!editor_ || !AddChild(editor_)) {
        editor_.reset();
        return;
    }
    editing_ = row.entry_.id_;
    auto weak =
        std::weak_ptr<SceneTreeView>(std::static_pointer_cast<SceneTreeView>(shared_from_this()));
    static_cast<void>(editor_->SetText(row.title_));
    editor_->SetSelection(0, row.title_.size());
    editor_->AddEventListener("blur", [weak](UI::ViewEvent&) {
        if (auto self = weak.lock()) {
            self->Commit(true);
        }
    });
    editor_->AddEventListener("key-command", [weak](UI::ViewEvent& event) {
        const auto key  = std::get_if<UI::TextCommand>(&event.GetValue());
        auto       self = weak.lock();
        if (!self || !self->editor_ || self->editor_->HasMarkedText() || !key) {
            return;
        }
        if (*key == UI::TextCommand::ENTER || *key == UI::TextCommand::ESCAPE) {
            event.PreventDefault();
            self->Commit(*key == UI::TextCommand::ENTER, true);
            self->RequestFocus();
        }
    });
    editor_->RequestFocus();
}

void SceneTreeView::Commit(bool accept, bool refocus) {
    auto       field = std::exchange(editor_, {});
    const auto id    = std::exchange(editing_, 0);
    if (!field) {
        return;
    }
    const auto name = field->GetText();
    static_cast<void>(RemoveChild(*field));
    const int i = Locate(id);
    if (accept && i >= 0 && name != RowAt(i).title_) {
        refocus_ = refocus;
        static_cast<void>(events_->TryPost(SceneRequest{Kind::RENAME, id, {}, name}));
    }
}
}
