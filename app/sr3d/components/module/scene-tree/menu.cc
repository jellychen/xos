/**
 * @file menu.cc
 * @brief Scene row commands anchored to the pointer and addressed by stable ID.
 */
#include "v.h"
#include "../button/v.h"
#include "../layout/v.h"
#include "app/sr3d/event/scene-copy.h"
#include "components/ui/view/x/popup.h"

namespace XOS::Sr3d::Detail {

void SceneTreeView::OpenMenu(int index, SkPoint point) {
    const auto* row = index >= 0 ? &RowAt(index) : nullptr;
    if (!model_.selectable_ || dragging_ || (row && (row->helper_ || row->excluded_))) {
        return;
    }
    const auto id = row ? row->entry_.id_ : 0;
    const bool folder = row && row->entry_.kind_ == SceneKind::FOLDER;
    const bool editable = model_.editable_;
    auto ids = std::make_shared<std::set<SceneId>>();
    if (row) {
        if (selection_.contains(id)) {
            *ids = selection_;
        } else {
            ids->insert(id);
            Select(index, false, false);
        }
        cursor_ = id;
    }
    // A collapsed group may contain protected children outside the realized viewport.
    bool removable = row && !row->locked_;
    bool lockable = row && row->entry_.kind_ == SceneKind::OBJECT;
    bool locked = row && row->locked_;
    if (folder || ids->size() > 1) {
        const auto& rows = std::as_const(model_.rows_);
        const int start = ids->size() == 1 ? visible_[index] : 0;
        int group = -1;
        bool inside = false;
        for (int i = start; i < int(rows.size()); ++i) {
            const auto& child = rows[i];
            if (folder && child.entry_.depth_ <= row->entry_.depth_) {
                inside = i == visible_[index];
            }
            if (child.entry_.depth_ <= group) {
                if (ids->size() == 1) {
                    break;
                }
                group = -1;
            }
            if (group < 0 && !ids->contains(child.entry_.id_)) {
                continue;
            }
            if (child.entry_.kind_ == SceneKind::FOLDER && group < 0) {
                group = child.entry_.depth_;
            } else if (child.entry_.kind_ == SceneKind::OBJECT) {
                removable &= !child.locked_ && !child.excluded_;
                if (inside) {
                    locked = !lockable ? child.locked_ : locked && child.locked_;
                    lockable = true;
                }
            }
        }
    }
    bool paste = false;
    events_->Publish(QueryScenePaste{[&] { paste = true; }});
    auto menu = Build::Column().Id("scene-context-menu").Padding(6).Radius(10)
        .Background(Tone("#262628", "#ffffff")).Attr("clip-to-outline", true)
        .Attr("box-shadow", "inset 0 0 0 1px #2effffff, inset 0 1px 0 #27ffffff");
    float height = 12;
    const auto owner = weak_from_this();
    const auto channel = std::weak_ptr<WindowEvents>(events_);
    const auto add = [&](Key label, Key icon, Kind kind, bool enabled = true) {
        auto click = [owner, channel, id, ids, folder, kind] {
            auto view = owner.lock();
            auto bus = channel.lock();
            if (!view || !bus) {
                return;
            }
            UI::Popup::Close(*view);
            if (kind == Kind::RENAME) {
                bus->Publish(SceneFocus{id, true});
                return;
            }
            SceneRequest request{kind, id};
            if (kind == Kind::CREATE) {
                request.target_ = folder ? id : 0;
            } else if (kind != Kind::PASTE) {
                request.ids_ = *ids;
            }
            static_cast<void>(bus->TryPost(std::move(request)));
        };
        menu.Children(Button(label, click, icon).Height(30).IconGap(9).IconSize(15)
            .Enabled(enabled).Opacity(enabled ? 1.f : .42f)
            .Attr("text-align", "left").Attr("hover-background", kRowHover)
            .Attr("focus-background", kRowHover).Attr("hover-border-color", "transparent")
            .Attr("pressed-border-color", "transparent").Attr("focus-ring-width", 0));
        height += 30;
    };
    const auto divider = [&] {
        menu.Children(Build::Column().Height(9).Padding(4).Children(Divider()));
        height += 9;
    };
    if (editable) {
        if (row) {
            add("@sceneCopy", "copy", Kind::COPY);
        }
        add("@scenePaste", "pbr-paste", Kind::PASTE, paste);
        divider();
        add("@sceneNewGroup", "tree-new", Kind::CREATE);
        if (row) {
            add("@sceneGroup", "tree-root", Kind::GROUP);
        }
    }
    if (row) {
        add("@sceneRename", "type", Kind::RENAME);
        if (!folder || row->count_) {
            divider();
            add(row->hidden_ ? "@show" : "@sceneHide", row->hidden_ ? "tree-eye" : "tree-hidden",
                Kind::VISIBILITY);
            if (lockable) {
                add(locked ? "@sceneUnlock" : "@sceneLock",
                    locked ? "tree-unlock" : "tree-lock", Kind::LOCK);
            }
        }
        if (editable) {
            divider();
            add("@meshDelete", "tree-trash", Kind::REMOVE, removable);
        }
    } else if (!editable) {
        return;
    }
    std::string error;
    auto panel = UI::BuildLayout(menu.Height(height), {}, error);
    if (!panel) {
        return;
    }
    panel->Layout(SkSize::Make(YGUndefined, height));
    const auto size = SkSize::Make(panel->GetBounds().width(), height);
    if (UI::Popup::OpenToolWindow(*this, panel, size, point, false, UI::RenderMode::GPU, 3) &&
        model_.animate_) {
        UI::Popup::AnimateContent(*panel);
    }
}

}
