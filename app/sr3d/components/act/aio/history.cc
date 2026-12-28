/**
 * @file history.cc
 * @brief Coordinate the bounded undo timeline of one Aio main window.
 */

#include "c.h"
#include "../../res/assets.h"
#include "app/sr3d/event/primitive.h"
#include "common/functional/scope-exit.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Send button availability independently of viewport and layout updates.
 */
void AioController::NotifyHistory() {
    if (const auto bus = events_.lock()) {
        const auto caption = [](const Change* item) -> std::string_view {
            if (!item) {
                return {};
            }
            if (const auto* edit = std::get_if<DocumentItem>(item)) {
                return edit->CaptionKey();
            }
            if (const auto* pane = std::get_if<PaneItem>(item)) {
                return pane->axis_ == PaneAxis::SIDEBAR_WIDTH ? "@resizeSidebar" : "@resizeScene";
            }
            if (std::holds_alternative<CameraItem>(*item)) {
                return "@orbit";
            }
            return std::holds_alternative<LanguageItem>(*item) ? "@language" : "@transform";
        };
        bus->Publish(HistoryStatus{
            history_.CanUndo(), history_.CanRedo(), caption(history_.Peek(false)),
            caption(history_.Peek(true))});
    }
}

/**
 * @brief Accept only new transactions from this document.
 * @param change Immutable end states of one edit.
 */
void AioController::Record(Change change, bool content) {
    if (!replaying_) {
        if (!std::holds_alternative<CameraItem>(change)) {
            if (const auto bus = events_.lock()) {
                bus->Publish(FinishNavigation{});
            }
        }
        if (auto* item = std::get_if<TransformItem>(&change)) {
            auto next = model_.Get();
            view_->Transport().RecordKeys(*item, next);
            if (!item->keys_.empty()) model_.Restore(std::move(next));
            content = true;
            MarkChanged();
            view_->Update(model_.Get());
        }
        history_.Push(std::move(change), content);
        NotifyHistory();
    }
}

/**
 * @brief Exclude popup lifetimes, loading indicators and transient failures.
 * @param before Document prior to the user action.
 * @param inserted Immutable mesh handles needed to redo a deletion-free insertion.
 * @param removal Roots retained for undoing a deletion.
 * @param placement Authored transform of the inserted sibling.
 */
void AioController::Remember(
    State                                 before,
    std::optional<ModelImport>            inserted,
    std::shared_ptr<ObjectRemoval>        removal,
    std::shared_ptr<const SavedTransform> placement) {
    const auto& current = model_.Get();
    // A mirror draft, including edits to its input, is one Apply/Cancel transaction.
    if (mirror_) {
        return;
    }
    const bool  content = before.objects_ != current.objects_ ||
                         before.SavedCamera() != current.SavedCamera() ||
                         before.simulation_ != current.simulation_ ||
                         before.lighting_ != current.lighting_ ||
                         !before.scene_.SameContent(current.scene_);
    if (content) {
        MarkChanged();
    } else if (
        before.selected_objects_ != current.selected_objects_ ||
        before.active_ != current.active_ || before.mode_ != current.mode_) {
        auto cleared = current;
        cleared.ClearReview();
        model_.Restore(std::move(cleared));
    }
    if (before.preview_ || before.auditing_) {
        return;
    }
    auto after = model_.Get();
    for (auto* snapshot : {&before, &after}) {
        snapshot->ClearReview();
        snapshot->physics_pinned_ = false;
        snapshot->project_name_.clear();
        snapshot->project_dirty_ = false;
        snapshot->file_status_.clear();
        snapshot->menu_         = Menu::NONE;
        snapshot->finish_library_.reset();
        snapshot->finish_split_ = 0;
        snapshot->map_channel_  = -1;
        snapshot->tint_channel_ = Channel::COLOR;
        snapshot->eyedropper_   = false;
        snapshot->copied_finish_.reset();
        snapshot->surface_ = {};
        snapshot->mesh_busy_     = false;
        snapshot->converting_solid_ = false;
        snapshot->channel_busy_  = false;
        snapshot->mesh_error_         = false;
        snapshot->subdivision_failed_ = false;
        snapshot->importing_     = false;
        snapshot->import_failed_ = false;
    }
    if (before != after) {
        Record(
            DocumentItem{
                std::move(before),
                std::move(after),
                std::move(inserted),
                std::move(removal),
                std::move(placement)},
            content);
    }
}

void AioController::DeleteSelection() {
    auto       before = model_.Get();
    const auto bus    = events_.lock();
    if (!bus || !before.CanRemoveSelection()) {
        return;
    }
    auto batch      = std::make_shared<ObjectRemoval>();
    batch->indices_ = before.selected_objects_;
    bus->Publish(ChangeRoots{batch, false});
    if (!batch->detached_) {
        return;
    }
    preparation_worker_.request_stop();
    sculpt_cache_ = std::make_shared<SculptCache>();
    model_.Apply(Command::DELETE_SELECTED, 0);
    Remember(std::move(before), {}, std::move(batch));
    view_->Update(model_.Get());
}

/**
 * @brief Restore geometry and metadata in dependency order without redispatching commands.
 * @param redo True to replay the next undone transaction.
 */
void AioController::Replay(bool redo) {
    const auto bus = events_.lock();
    if (!bus || replaying_) {
        return;
    }
    const auto* change = history_.Step(redo);
    if (!change) {
        return;
    }
    replaying_       = true;
    const auto guard = Common::ScopeExit([this]() noexcept { replaying_ = false; });
    /*
     * Reviewing a finding is not an extra undo step. Content restores already clear
     * the report. A camera restore must also release the temporary framing first.
     */
    if (std::holds_alternative<CameraItem>(*change) && !model_.Get().Findings().empty()) {
        model_.Apply(Command::AUDIT_FOCUS, -1);
        view_->Update(model_.Get());
    }
    if (const auto* pane = std::get_if<PaneItem>(change)) {
        bus->Publish(RestorePane{redo ? pane->after_ : pane->before_, pane->axis_});
    } else if (const auto* language = std::get_if<LanguageItem>(change)) {
        if (SetLanguage(redo ? language->after_ : language->before_)) {
            bus->Publish(LocaleChanged{});
            view_->Update(model_.Get());
        } else {
            static_cast<void>(history_.Step(!redo));
        }
    } else if (const auto* camera = std::get_if<CameraItem>(change)) {
        bus->Publish(RestoreCamera{redo ? camera->after_ : camera->before_});
    } else if (const auto* transform = std::get_if<TransformItem>(change)) {
        if (!transform->keys_.empty()) {
            auto next = model_.Get();
            for (const auto& keys : transform->keys_) {
                auto& m = next.objects_[keys.index_].motion_;
                m.keys_ = redo ? keys.after_ : keys.before_;
                m.curves_ = redo ? keys.next_curves_ : keys.prior_curves_;
            }
            model_.Restore(std::move(next));
        }
        bus->Publish(RestoreTransforms{redo ? transform->after_ : transform->before_});
        MarkChanged();
        view_->Update(model_.Get());
    } else {
        const auto& document = std::get<DocumentItem>(*change);
        const auto& previous = model_.Get();
        auto        state    = document.Restore(previous, redo);
        if (document.removal_) {
            const bool restore = document.removal_->insertion_ == redo;
            bus->Publish(ChangeRoots{document.removal_, restore});
            if (bool(document.removal_->detached_) == restore) {
                static_cast<void>(history_.Step(!redo));
                return;
            }
        }
        if (redo && document.inserted_) {
            if (document.inserted_->exact_ || (state.objects_.back().kind_ < 0 && !state.objects_.back().version_)) {
                bus->Publish(ModelOpened{*document.inserted_});
            } else {
                if (!bus->Publish(PrimitiveAdded{*document.inserted_})) {
                    static_cast<void>(history_.Step(!redo));
                    return;
                }
                if (document.placement_ &&
                    !bus->Publish(RestoreTransforms{{*document.placement_}})) {
                    bus->Publish(TrimDocument{previous.objects_.size()});
                    static_cast<void>(history_.Step(!redo));
                    return;
                }
            }
        }
        if (previous.objects_.size() == state.objects_.size() && state.Single()) {
            const auto& spec = state.objects_[state.active_].generator_;
            if (spec && spec != previous.objects_[state.active_].generator_) {
                bus->Publish(PrimitiveRebuilt{state.active_, *spec, MakePrimitive(*spec)});
            }
        }
        state.physics_pinned_ = previous.physics_pinned_;
        state.project_name_  = previous.project_name_;
        state.copied_finish_ = previous.copied_finish_;
        if (state.CanFinish() && state.tab_ == 0) {
            state.finish_split_ = previous.finish_split_;
        }
        state.project_dirty_ = previous.project_dirty_;
        const bool changed   = previous.objects_ != state.objects_ ||
                             previous.SavedCamera() != state.SavedCamera() ||
                             previous.simulation_ != state.simulation_ ||
                             previous.lighting_ != state.lighting_ ||
                             !previous.scene_.SameContent(state.scene_);
        model_.Restore(std::move(state));
        if (changed) {
            MarkChanged();
        }
        view_->Update(model_.Get());
        if (!redo && document.inserted_) {
            bus->Publish(TrimDocument{model_.Get().objects_.size()});
        }
        SchedulePass();
    }
    NotifyHistory();
}

}
