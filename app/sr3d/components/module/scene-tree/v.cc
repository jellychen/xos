/**
 * @file v.cc
 * @brief Keep the hierarchy independent of scrolling properties.
 */

#include "v.h"
#include "components/ui/intl/localization-manager.h"

#include "../scene-header/v.h"
#include "../scene-cell/v.h"
#include "../scene-disclosure/v.h"
#include "../section/v.h"

#include "../layout/v.h"
#include "../button/v.h"

#include <algorithm>
#include <cmath>

namespace XOS::Sr3d::Detail {

namespace {
/** @brief Stop after the first visible row for the root guide or eight for auto sizing. */
int VisibleRows(const State& state, int limit) {
    if (!state.expanded_) {
        return 0;
    }

    /*
     * Stop counting once additional rows can no longer affect the automatic height.
     */
    int count = 0;
    for (int i = 0; i < int(state.scene_.rows_.size()) && count < limit; ++i) {
        const auto& row = state.scene_.rows_[i];
        if (row.kind_ == SceneKind::FOLDER) {
            ++count;
            if (!row.expanded_) {
                i = state.scene_.End(i) - 1;
            }
        } else if (
            row.kind_ == SceneKind::LIGHT ? state.LightWorkspace() && state.filter_ != 1
                                          : state.filter_ != 2) {
            ++count;
        }
    }
    count += ShowRepairSource(state) ||
             (!state.objects_.empty() && state.mode_ == Mode::RENDER && state.filter_ != 1);

    return std::min(limit, count);
}
}

/** @brief Size the panel in whole rows until the scrollbar takes over. */
float SceneHeight(const State& state) {
    return kSectionHeight + kSceneRootHeight + kSceneInset +
           VisibleRows(state, 8) * kSceneRowHeight;
}

/**
 * @brief Keep the hierarchy independent of scrolling properties.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
Node SceneTree(const State& state, const Dispatch& send) {
    const Key label =
        state.SampleRoot() && state.filename_.empty() ? "Cloud Dragon" : "@collection";
    const auto        toggle = Bind(send, Command::TREE);
    const SceneBranch root{.depth_ = -1, .children_ = true};
    auto              tree =
        Build::Column()
            .Id("scene")
            .Attr("padding-bottom", kSceneInset)
            .Attr("flex-shrink", 0)
            .Background(kPanel)
            .Attr("box-shadow", Tone("inset 0 0 0 0.5px #0dffffff", "inset 0 0 0 0.5px #16233348"))
            .Radius(kPanelRadius)
            .Children(
                SceneHeader(state, send),
                Build::Column()
                    .Attr("position", "absolute")
                    .Attr("left", 13)
                    .Attr("right", 13)
                    .Attr("top", kSectionHeight - 1)
                    .Children(SectionRule()),
                Row(0)
                    .Id("scene-collection")
                    .Attr("hover-background", Tone("#0cffffff", "#10243d5a"))
                    .Radius(6)
                    .Height(kSceneRootHeight)
                    .PaddingHorizontal(9)
                    .Children(
                        root.Guides(0)
                            .Id("scene-root-guide")
                            .Opacity(VisibleRows(state, 1) ? 1.f : 0.f),
                        SceneDisclosure(0, label, state.expanded_, toggle),
                        Button(label, toggle, "tree-root")
                            .Attr("hover-background", "transparent")
                            .PaddingHorizontal(2)
                            .IconSize(14)
                            .IconGap(7)
                            .Height(kSceneRootHeight)));
    /*
     * Retain the frame source even at the closed endpoint. A zero-size node cannot
     * receive the first frame when the collection is expanded again.
     */
    tree.Children(
        Build::Column().Id("scene-slot").Grow(1).Attr("flex-basis", 0).Attr("min-height", 1));
    return tree;
}

SceneTreeView::SceneTreeView(const std::shared_ptr<WindowEvents>& events)
    : events_(events), send_(ActionPublisher(events)), list_(std::make_shared<UI::ListView>()) {
    SetSize("100%", "100%");
    SetFocusable(true);
    SetClipToOutline(true);
    SetAttribute("focus-ring-width", "0");
    SetAttribute("id", "scene-rows");
    // Reserve the same trailing inset as the header without clipping the row's rounded end.
    list_->EditLayout([](YGNodeRef node) {
        YGNodeStyleSetHeightPercent(node, 100);
        YGNodeStyleSetMargin(node, YGEdgeRight, kSceneInset - UI::ListView::scrollbar_gutter_width_);
    });
    list_->SetRowHeight(kSceneRowHeight);
    list_->SetSmoothScrolling(true);
    list_->SetAttribute("scrollbar-gutter", "stable");
    list_->SetAttribute("scrollbar-width", "6");
    list_->SetAttribute("scrollbar-right", "5");
    list_->SetAttribute("scrollbar-track-color", "transparent");
    list_->SetAttribute("scrollbar-thumb-color", Tone("#77777d", "#465365"));
    list_->SetAttribute("scrollbar-hover-only", "true");
    list_->AddEventListener("scroll-changed", [this](UI::ViewEvent&) {
        FinishFold();
        scrolling_ = false;
        if (editing_) {
            Commit(true);
        }
    });
    list_->SetAccessibleRows(
        [this](std::size_t row) { return RowAt(LogicalRow(int(row))).title_; },
        [this](std::size_t row) { Select(LogicalRow(int(row)), false, false); });
    AddChild(list_);
    changed_ =
        events->Subscribe<SceneChanged>([this](const SceneChanged& scene) { Present(scene); });
    focus_ = events->Subscribe<SceneFocus>(
        [this](const SceneFocus& focus) { Reveal(focus.id_, focus.edit_); });
}

void SceneTreeView::Mount(UI::ElementGroup& workspace) {
    if (auto* parent = dynamic_cast<UI::ElementGroup*>(GetParent())) {
        static_cast<void>(parent->RemoveChild(*this));
    }
    collection_ = workspace.FindViewById("scene-collection");
    auto arrow  = workspace.FindViewById(ArrowId(0));
    if (root_arrow_ && arrow && root_arrow_ != arrow) {
        TurnDisclosure(*root_arrow_, *arrow, model_.animate_);
    }
    root_arrow_ = std::move(arrow);
    auto slot   = std::dynamic_pointer_cast<UI::ElementGroup>(workspace.FindViewById("scene-slot"));
    if (slot && slot->AddChild(shared_from_this()) && refocus_) {
        RequestFocus();
    }
    refocus_ = false;
    if (slot && fold_) {
        /*
         * Exclude document projection and inspector assembly from the animation.
         */
        if (fold_->start_ == Clock::time_point{}) {
            fold_->start_ = Clock::now();
        }
        DisplayFold();
    }
}

/** @brief Share row metadata on the frequent path where only viewport selection changed. */
void SceneTreeView::Synchronize(const State& state, bool force, const State* before) {
    const auto locale = UI::LocalizationManager::GetInstance().GetLocale();
    if (before && !force && locale_ == locale && state.mode_ == Mode::OBJECT &&
        before->mode_ == state.mode_ && before->page_ == state.page_ &&
        state.scene_.rows_.size() == before->scene_.rows_.size() &&
        state.objects_ == before->objects_ && state.solo_objects_ == before->solo_objects_ &&
        state.lighting_ == before->lighting_ && before->active_light_ == state.active_light_ &&
        before->filter_ == state.filter_ && before->repaired_ == state.repaired_ &&
        before->filename_ == state.filename_ && before->scene_extra_ == state.scene_extra_ &&
        model_.expanded_ == state.expanded_ && model_.editable_ == state.ObjectReady() &&
        model_.selectable_ == (state.ViewportReady() && !state.eyedropper_) &&
        state.animate_ == model_.animate_ && object_rows_.size() == state.objects_.size()) {
        auto next = model_;
        // Renaming does not affect visibility, grouping, array indices or selection.
        const bool simple = before->scene_.rows_.VisitChanges(
            state.scene_.rows_, [&](auto i, const auto& old, const auto& row) {
                if (old.id_ != row.id_ || old.depth_ != row.depth_ ||
                    old.expanded_ != row.expanded_ || old.index_ != row.index_ ||
                    old.kind_ != row.kind_ || row.alias_.empty()) {
                    return false;
                }
                next.rows_[i].entry_.alias_ = row.alias_;
                next.rows_[i].title_        = row.alias_;
                return true;
            });
        const bool changed = before->selected_objects_ != state.selected_objects_ ||
                             before->active_ != state.active_;
        if (simple && (!changed || state.scene_extra_.empty())) {
            if (changed) {
                for (int i : before->selected_objects_) {
                    if (!state.selected_objects_.contains(i)) {
                        next.rows_[object_rows_[i]].selected_ = false;
                    }
                }
                for (int i : state.selected_objects_) {
                    if (!before->selected_objects_.contains(i)) {
                        next.rows_[object_rows_[i]].selected_ = true;
                    }
                }
                next.active_ =
                    state.selected_objects_.empty()
                        ? 0
                        : std::as_const(next.rows_)[object_rows_[state.active_]].entry_.id_;
            }
            if (model_ != next) {
                metadata_update_ = true;
                events_->Publish(next);
                metadata_update_ = false;
            }
            return;
        }
    }
    locale_         = locale;
    const auto next = DescribeScene(state);
    if (force || next != model_) {
        events_->Publish(next);
    }
}

void SceneTreeView::Present(const SceneChanged& scene) {
    if (scene == model_) {
        return;
    }
    PrepareFold(scene);
    if (dragging_) {
        StopDrag(false);
    }
    const bool reveal =
        scene.active_ && (model_.active_ != scene.active_ ||
                          model_.rows_.size() != scene.rows_.size() || !model_.expanded_);
    /*
     * Keep untouched rows mounted, including their hover and focus states. For a large
     * range, one refresh of the realized viewport is cheaper than one lookup per row.
     */
    const auto       limit = list_->GetRealizedCount();
    std::vector<int> changes;
    if (metadata_update_) {
        model_.rows_.VisitChanges(scene.rows_, [&](auto index, const auto&, const auto& next) {
            if (changes.size() < limit) {
                changes.push_back(static_cast<int>(index));
            }
            if (next.selected_) {
                selection_.insert(next.entry_.id_);
            } else {
                selection_.erase(next.entry_.id_);
            }
            return true;
        });
    } else {
        selection_.clear();
        object_rows_.clear();
        int position = 0;
        for (const auto& row : scene.rows_) {
            if (row.selected_ && !row.helper_) {
                selection_.insert(row.entry_.id_);
            }
            if (row.entry_.kind_ == SceneKind::OBJECT && !row.helper_) {
                const auto index = std::size_t(row.entry_.index_);
                if (index >= object_rows_.size()) {
                    object_rows_.resize(index + 1);
                }
                object_rows_[index] = position;
            }
            ++position;
        }
    }
    model_ = scene;
    SetVisible(model_.expanded_ || fold_.has_value());
    if (reveal && !refocus_) {
        cursor_ = anchor_ = model_.active_;
    }
    if (!metadata_update_) {
        Rebuild();
    } else if (changes.size() == limit) {
        list_->RefreshItems(0, visible_.size());
    } else {
        for (const int index : changes) {
            const auto row = std::lower_bound(visible_.begin(), visible_.end(), index);
            if (row != visible_.end() && *row == index) {
                list_->RefreshItem(static_cast<std::size_t>(row - visible_.begin()));
            }
        }
    }
    if (landing_) {
        pending_ = landing_;
        SetFrameUpdatesEnabled(true);
    } else if (reveal && model_.expanded_ && !pending_) {
        pending_ = model_.active_;
    }
    if (pending_) {
        SetFrameUpdatesEnabled(true);
    }
}

void SceneTreeView::Rebuild() {
    visible_.clear();
    int collapsed = -1;
    for (int i = 0; i < int(model_.rows_.size()); ++i) {
        const auto& row = std::as_const(model_.rows_)[i];
        if (collapsed >= 0 && row.entry_.depth_ > collapsed) {
            continue;
        }
        collapsed = -1;
        if (!row.visible_) {
            continue;
        }
        visible_.push_back(i);
        if (row.entry_.kind_ == SceneKind::FOLDER && !row.entry_.expanded_ &&
            !opened_.contains(row.entry_.id_)) {
            collapsed = row.entry_.depth_;
        }
    }
    /*
     * Walk the filtered preorder backwards. One bit per level tells a recycled row
     * which rails must reach the next sibling, even when the parent is offscreen.
     */
    static_assert(SceneOutline::kMaxDepth < 63);
    rails_.resize(visible_.size());
    std::uint64_t following = 0;
    for (int i = int(visible_.size()) - 1; i >= 0; --i) {
        const auto bit = std::uint64_t{1} << RowAt(i).entry_.depth_;
        following &= (bit << 1) - 1;
        rails_[i] = following;
        following |= bit;
    }
    if (fold_ && fold_->id_ && !fold_->strip_) {
        StageChildren();
    }
    RefreshList();
}

/**
 * @brief Leave a single movable gap for the clipped descendants during disclosure.
 */
void SceneTreeView::RefreshList() {
    const auto count = visible_.size() - (fold_ && fold_->opening_ ? fold_->count_ : 0);
    if (list_->SetUniformItemCount(count)) {
        list_->RefreshItems(0, count);
        return;
    }
    list_->SetItems(
        count,
        [] { return std::make_shared<UI::ElementGroup>(); },
        [this](UI::Element& row, std::size_t i) {
            BindRow(row, LogicalRow(int(i)));
            if (fold_ && fold_->strip_ && int(i) >= fold_->first_) {
                row.SetTransform(SkMatrix::Translate(0, fold_->gap_));
            }
        });
}

void SceneTreeView::BindRow(UI::Element& view, std::size_t index) {
    /*
     * A recycled row may previously have followed an expanding folder.
     */
    view.SetTransform(SkMatrix::I());
    auto&      group    = static_cast<UI::ElementGroup&>(view);
    auto       row      = RowAt(int(index));
    const auto previous = row.expandable_ ? group.FindViewById(ArrowId(row.entry_.id_)) : nullptr;
    if (!group.GetChildren().empty()) {
        static_cast<void>(group.RemoveChild(*group.GetChildren().front()));
    }
    if (dragging_) {
        row.selected_ = moving_.contains(row.entry_.id_);
    }
    if (opened_.contains(row.entry_.id_)) {
        row.entry_.expanded_ = true;
        row.icon_            = "tree-folder-open";
    }
    const auto self =
        std::weak_ptr<SceneTreeView>(std::static_pointer_cast<SceneTreeView>(shared_from_this()));
    const SceneBranch branch{
        row.entry_.depth_,
        rails_[index],
        row.expandable_,
        row.expandable_ && (row.entry_.expanded_ || (fold_ && row.entry_.id_ == fold_->id_))};
    auto cell = SceneCell(model_, row, branch, width_, [self, id = row.entry_.id_](Kind kind) {
        if (auto tree = self.lock()) {
            tree->Action(tree->Locate(id), kind);
        }
    });
    std::string error;
    if (auto child = UI::BuildLayout(cell, {}, error)) {
        group.AddChild(std::move(child));
        if (previous) {
            if (auto arrow = group.FindViewById(ArrowId(row.entry_.id_))) {
                TurnDisclosure(*previous, *arrow, model_.animate_);
            }
        }
    }
}

void SceneTreeView::Action(int index, Kind kind) {
    if (index < 0) {
        return;
    }
    const auto& row = RowAt(index);
    if (!model_.selectable_ && kind != Kind::EXPAND) {
        if (row.entry_.kind_ == SceneKind::OBJECT) {
            send_(kind == Kind::LOCK ? Command::LOCKED : Command::VISIBILITY, row.entry_.index_);
        }
        return;
    }
    const auto id    = row.entry_.id_;
    const bool batch = (kind == Kind::VISIBILITY || kind == Kind::LOCK) && selection_.contains(id);
    if (kind == Kind::REMOVE && !model_.editable_ && row.entry_.kind_ == SceneKind::LIGHT) {
        send_(Command::REMOVE_LIGHT, row.entry_.index_);
        return;
    }
    static_cast<void>(
        events_->TryPost(SceneRequest{kind, id, batch ? selection_ : std::set<SceneId>{id}}));
}

int SceneTreeView::Locate(SceneId id) const {
    for (int i = 0; i < int(visible_.size()); ++i) {
        if (RowAt(i).entry_.id_ == id) {
            return i;
        }
    }
    return -1;
}

const SceneRow& SceneTreeView::RowAt(int i) const {
    return model_.rows_[visible_[i]];
}

int SceneTreeView::Hit(float y) const {
    double top = y + list_->GetScrollOffset();
    if (fold_ && fold_->strip_ && top >= fold_->first_ * kSceneRowHeight) {
        const auto local = top - fold_->first_ * kSceneRowHeight;
        const auto gap   = fold_->gap_;
        if (local < gap) {
            return fold_->opening_ ? int(top / kSceneRowHeight) : -1;
        }
        top += (fold_->opening_ ? fold_->count_ * kSceneRowHeight : 0) - gap;
    }
    const int i = int(top / kSceneRowHeight);
    return top >= 0 && i < int(visible_.size()) ? i : -1;
}

void SceneTreeView::OnLayout() {
    const float width = GetBounds().width();
    if (width > 0 && width != width_) {
        if (fold_ && fold_->strip_) {
            FinishFold();
        }
        width_ = width;
        if (!visible_.empty()) {
            list_->RefreshItems(0, visible_.size());
        }
    }
    if (pending_) {
        SetFrameUpdatesEnabled(true);
    }
}

void SceneTreeView::Reveal(SceneId id, bool edit) {
    pending_   = id;
    edit_next_ = edit;
    SetFrameUpdatesEnabled(true);
    Invalidate();
}

void SceneTreeView::ScrollPending() {
    const int i     = Locate(pending_);
    pending_        = 0;
    const bool edit = std::exchange(edit_next_, false);
    if (i < 0) {
        return;
    }
    const double top    = i * kSceneRowHeight;
    const double height = GetBounds().height();
    from_               = list_->GetScrollOffset();
    destination_ =
        std::clamp(from_, std::max(0., top - std::max(0., height - kSceneRowHeight)), top);
    if (edit || !model_.animate_ || std::abs(from_ - destination_) < 1) {
        scrolling_ = false;
        list_->ScrollTo(destination_);
        if (edit) {
            Edit(i);
        }
    } else {
        // Large jumps should finish with readable motion near the destination.
        const double reach = std::max(1., height * 1.25);
        from_              = std::clamp(from_, destination_ - reach, destination_ + reach);
        start_             = Clock::now();
        scrolling_         = true;
    }
}
}
