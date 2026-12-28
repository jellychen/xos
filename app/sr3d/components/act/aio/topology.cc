/**
 * @file topology.cc
 * @brief Commit polygon transactions to the owning document and its history.
 */
#include "c.h"
#include "common/thread/sequenced-task-runner.h"
#include "../../module/base/mesh-label.h"
#include "app/sr3d/event/extracted-faces.h"
#include "app/sr3d/event/scene-focus.h"
#include "app/sr3d/model/face-patch.h"
#include "app/sr3d/model/mirror.h"
#include "app/sr3d/model/sculpt-channels.h"
#include "components/nerion/scene/geometry.h"
#include <algorithm>
#include <iterator>
#include <utility>

namespace XOS::Sr3d::Detail {

/**
 * @brief Convert components against the same topology that produced their ids.
 * @param command Domain switch or handle activation, including the loop cut shortcut.
 * @param value Handle kind or zero.
 * @param cage Committed topology before the dashboard refresh, or null for a direct action.
 */
bool AioController::ApplyEditTool(Command command, int value, std::shared_ptr<const Cage> cage) {
    auto before = model_.Get();
    model_.Apply(command, value);
    if (!before.parts_.empty() && before.selection_ != model_.Get().selection_) {
        if (!cage) {
            if (const auto bus = events_.lock()) {
                bus->Publish(
                    ReadCage{before.active_, [&cage](auto source) { cage = std::move(source); }});
            }
        }
        if (cage) {
            auto state = model_.Get();
            state.parts_ =
                ConvertSelection(*cage, before.selection_, state.selection_, before.parts_);
            model_.Restore(std::move(state));
        }
    }
    if (before == model_.Get()) {
        return false;
    }
    Remember(std::move(before));
    return true;
}

/**
 * @brief Commit one click or marquee without storing intermediate pointer positions.
 * @param pick Incoming ordered component ids.
 */
void AioController::PickParts(const PartPick& pick) {
    if (mirror_ && (mirror_->applying_ || mirror_->dragging_ ||
                    pick.action_ == MeshAction::LOOP || pick.action_ == MeshAction::RING_CUT)) {
        return;
    }
    if (profile_) {
        view_->PromptProfile();
        return;
    }
    auto state = model_.Get();
    if (!state.MeshEditing() || state.mesh_busy_ || state.active_ != pick.object_ ||
        state.selection_ != pick.domain_) {
        return;
    }
    if (pick.action_ == MeshAction::LOOP || pick.action_ == MeshAction::RING_CUT) {
        const bool cut = pick.action_ == MeshAction::RING_CUT;
        const auto bus = events_.lock();
        if (!bus || state.selection_ != 1 || pick.ids_.size() != 1 ||
            (cut && state.handle_tool_ != MeshHandle::LOOP_CUT)) {
            return;
        }
        const auto& item = state.objects_[state.active_];
        if (item.generator_ || item.locked_) {
            return;
        }
        std::shared_ptr<const Cage> source;
        bus->Publish(ReadCage{state.active_, [&source](auto cage) { source = std::move(cage); }});
        if (!source) {
            return;
        }
        MeshRequest request{
            .action_       = pick.action_,
            .domain_       = 1,
            .level_        = item.version_ ? item.version_->level_ : 0,
            .segments_     = cut ? state.bevel_segments_ : 1,
            .cut_position_ = pick.position_,
            .selected_     = pick.ids_};
        state.mesh_busy_  = true;
        state.mesh_error_ = false;
        model_.Restore(std::move(state));
        view_->Update(model_.Get());
        RunMesh(std::move(source), std::move(request));
        return;
    }
    if (pick.toggle_) {
        PartIds next;
        std::set_symmetric_difference(
            state.parts_.begin(),
            state.parts_.end(),
            pick.ids_.begin(),
            pick.ids_.end(),
            std::back_inserter(next));
        state.parts_ = std::move(next);
    } else {
        state.parts_ = pick.ids_;
    }
    if (!state.mesh_error_ && state.parts_ == model_.Get().parts_) {
        return;
    }
    if (state.selection_ == 0 && state.parts_.size() == 1 &&
        (state.tool_ == ViewportTool::SCALE || state.tool_ == ViewportTool::ROTATE)) {
        state.tool_ = ViewportTool::MOVE;
    }
    if (state.parts_.empty()) {
        state.handle_tool_ = MeshHandle::NONE;
    }
    state.mesh_error_ = false;
    auto before       = model_.Get();
    model_.Restore(std::move(state));
    Remember(std::move(before));
    view_->Update(model_.Get());
}

/**
 * @brief Capture one mesh and evaluate it off the render thread.
 * @param command Preview or operator intent.
 * @param value Absolute level or operation id.
 */
void AioController::EditMesh(Command command, int value) {
    auto       state = model_.Get();
    const auto bus   = events_.lock();
    if (!bus || !state.MeshEditing() || !state.CanEdit() || state.mesh_busy_) {
        return;
    }
    const auto& item  = state.objects_[state.active_];
    const int   level = item.version_ ? item.version_->level_ : 0;
    MeshRequest request;
    request.action_ =
        command == Command::MESH_LEVEL ? MeshAction::PREVIEW : static_cast<MeshAction>(value);
    request.level_ = command == Command::MESH_LEVEL ? value : level;
    if (request.action_ == MeshAction::PREVIEW && request.level_ == level) {
        return;
    }
    if (item.generator_ && request.action_ < MeshAction::ALL) {
        return;
    }
    if (request.action_ == MeshAction::EXTRACT && state.selection_ != 2) {
        return;
    }
    if (request.action_ == MeshAction::APPLY && level == 0) {
        return;
    }
    if (request.action_ == MeshAction::PREVIEW &&
        (request.level_ > kMaxPreviewLevel || request.level_ < 0)) {
        return;
    }
    if (request.action_ > MeshAction::MIRROR && request.action_ < MeshAction::ALL &&
        request.action_ != MeshAction::SOLIDIFY && request.action_ != MeshAction::COPLANAR &&
        state.parts_.empty()) {
        return;
    }
    request.domain_    = state.selection_;
    request.selected_  = state.parts_;
    request.axis_      = state.axis_;
    request.positive_  = state.positive_;
    request.amount_    = state.distance_ * .001f;
    request.tolerance_ = MirrorDistance(state.tolerance_);
    std::shared_ptr<const Cage> source;
    bus->Publish(ReadCage{state.active_, [&source](auto cage) { source = std::move(cage); }});
    /*
     * A shortcut must respect the same budget as a disabled inspector button,
     * even before the first edit has created a version for an imported mesh.
     */
    if (source && request.action_ == MeshAction::PREVIEW &&
        !FitsSubdivision(source->corners_.size(), request.level_)) {
        return;
    }
    if (!source || command == Command::MESH_ACTION) {
        state.menu_ = Menu::NONE;
    }
    state.mesh_error_ = !source;
    state.mesh_busy_  = bool(source);
    const bool closeMenu = model_.Get().menu_ != state.menu_;
    model_.Restore(std::move(state));
    if (!source) {
        view_->Update(model_.Get());
        return;
    }
    RunMesh(std::move(source), std::move(request));
    // Lock commands immediately. Avoid painting a disabled frame for short operations.
    mesh_busy_ticket_.Cancel();
    if (!closeMenu && app_) {
        mesh_busy_ticket_ = app_->GetTaskRunner().TryPostCancelableAt(
            Common::TaskQueue::Task([this, ticket = mesh_ticket_] {
                if (ticket == mesh_ticket_ && view_ && model_.Get().mesh_busy_) {
                    view_->Update(model_.Get());
                }
            }),
            Common::Deadline::Clock::now() + std::chrono::milliseconds(120));
    }
    if (closeMenu || !mesh_busy_ticket_) {
        view_->Update(model_.Get());
    }
}

/**
 * @brief Hold a released edge profile open for segment adjustments.
 * @param drag Absolute handle position relative to the immutable source.
 */
void AioController::OnHandle(PartDrag drag) {
    using Phase       = TransformChanged::Phase;
    const auto& state = model_.Get();
    if (mirror_) {
        if (!mirror_->applying_ && state.active_ == drag.object_ && !drag.amount_) {
            RequestMirror(std::move(drag));
        }
        return;
    }
    if (part_commit_) {
        return;
    }
    if (drag.amount_) {
        if (!part_active_) {
            profile_segments_ = state.bevel_segments_;
        }
        if (state.handle_tool_ == MeshHandle::BEVEL || state.handle_tool_ == MeshHandle::ROUND) {
            drag.amount_ = std::abs(*drag.amount_);
        }
        if (state.ProfileActive() && drag.phase_ == Phase::COMMIT) {
            drag.phase_ = Phase::PREVIEW;
            profile_    = drag;
        }
        if (state.selection_ == 2 && (state.handle_tool_ == MeshHandle::EXTRUDE ||
                                      state.handle_tool_ == MeshHandle::INSET)) {
            if (drag.phase_ == Phase::PREVIEW) {
                face_preview_ = drag;
            } else {
                face_preview_.reset();
            }
        }
        view_->HandleValue(*drag.amount_, profile_segments_, profile_.has_value());
    }
    DragParts(drag);
}

/** @brief Only a confirmation changes the document for an edge bevel. */
void AioController::AcceptProfile() {
    if (!profile_) {
        return;
    }
    const auto width = *profile_->amount_;
    profile_.reset();
    view_->HandleValue(width, profile_segments_);
    part_commit_ = true;
    if (pending_drag_) {
        pending_drag_->phase_ = TransformChanged::Phase::COMMIT;
    } else if (profile_result_) {
        // The immutable version already on screen is also the version kept in history.
        const auto result = std::exchange(profile_result_, std::nullopt);
        FinishMesh(*result);
    }
    // Otherwise the in-flight worker already owns the final width and segment count.
}

/**
 * @brief Always transform the gesture's original positions, never the last preview.
 * @param drag Unique vertex indices and object-relative delta.
 */
void AioController::DragParts(const PartDrag& drag) {
    using Phase         = TransformChanged::Phase;
    const auto& current = model_.Get();
    if (current.mode_ != Mode::EDIT || current.active_ != drag.object_ ||
        (!part_active_ && current.mesh_busy_)) {
        return;
    }
    if (drag.phase_ == Phase::CANCEL) {
        CancelParts();
        return;
    }
    if (!part_active_) {
        auto state       = current;
        state.mesh_busy_ = true;
        model_.Restore(std::move(state));
        part_active_ = true;
    }
    profile_result_.reset();
    if (part_running_) {
        pending_drag_ = drag;
        part_commit_  = drag.phase_ == Phase::COMMIT;
        return;
    }
    part_running_ = true;
    part_commit_  = drag.phase_ == Phase::COMMIT;
    MeshRequest request;
    const auto& version = current.objects_[current.active_].version_;
    request.level_      = version ? version->level_ : 0;
    if (drag.amount_) {
        switch (current.handle_tool_) {
        case MeshHandle::EXTRUDE: request.action_ = MeshAction::EXTRUDE; break;
        case MeshHandle::INSET:   request.action_ = MeshAction::INSET; break;
        case MeshHandle::ROUND:
        case MeshHandle::BEVEL:
            request.action_   = MeshAction::BEVEL;
            request.segments_ = profile_segments_;
            break;
        default: CancelParts(); return;
        }
        request.individual_ = drag.individual_;
        request.amount_     = *drag.amount_;
        request.domain_   = current.selection_;
        request.selected_ = current.parts_;
    }
    RunMesh(drag.source_, std::move(request), drag);
}

/**
 * @brief Restore the exact document surface after capture loss or an aborted gesture.
 */
void AioController::CancelParts() {
    face_preview_.reset();
    if (!part_active_) {
        return;
    }
    profile_.reset();
    profile_result_.reset();
    view_->HandleValue(0, model_.Get().bevel_segments_);
    ++mesh_ticket_;
    mesh_worker_.request_stop();
    pending_drag_.reset();
    edit_source_.reset();
    pending_domain_.reset();
    part_active_ = part_running_ = part_commit_ = false;
    auto state                                  = model_.Get();
    state.mesh_busy_                            = false;
    model_.Restore(std::move(state));
    if (const auto bus = events_.lock()) {
        bus->Publish(PartPreview{});
    }
}

/**
 * @brief Launch a bounded operation and serialize its result back to the UI.
 * @param source Control geometry shared by all updates of one drag.
 * @param request Native operation parameters.
 * @param drag Absolute selection deformation, if any.
 */
void AioController::RunMesh(
    std::shared_ptr<const Cage> source,
    MeshRequest                 request,
    std::optional<PartDrag>     drag) {
    edit_source_ = source;
    mesh_worker_ = std::jthread([weak    = events_,
                                 ticket  = ++mesh_ticket_,
                                 source  = std::move(source),
                                 drag    = std::move(drag),
                                 request = std::move(request)](std::stop_token stop) {
        MeshReady result{.ticket_ = ticket};
        const bool extract = !drag && request.action_ == MeshAction::EXTRACT;
        if (extract) {
            try {
                const auto patch = CopyFacePatch(*source, request.selected_, stop);
                if (patch && EditSurface(*patch)) {
                    result.version_ = EvaluateMesh(patch, {}, stop);
                }
            } catch (const std::exception&) {
                result.version_.reset();
            }
        } else if (drag && !drag->amount_) {
            try {
                auto candidate = std::make_shared<Cage>(*source);
                for (auto id : *drag->vertices_) {
                    candidate->points_[id] =
                        glm::vec3(drag->delta_ * glm::vec4(source->points_[id], 1));
                }
                result.version_ = EvaluateMesh(candidate, request, stop);
            } catch (const std::exception&) {
                result.version_.reset();
            }
        } else if (request.action_ >= MeshAction::ALL) {
            try {
                result.selection_ = std::make_shared<PartIds>(SelectParts(*source, request));
            } catch (const std::exception&) {
                result.selection_.reset();
            }
        } else {
            auto mapped     = std::make_shared<PartIds>();
            result.version_ = EvaluateMesh(source, request, stop, mapped.get());
            if (result.version_) {
                result.selection_ = std::move(mapped);
            } else if (!drag && request.level_ > 0 &&
                       (request.action_ == MeshAction::PREVIEW ||
                        request.action_ == MeshAction::APPLY)) {
                result.subdivision_failed_ = true;
            }
        }
        while (!stop.stop_requested()) {
            const auto channel = weak.lock();
            if (!channel || (extract ? channel->TryPost(ExtractedFaces{result})
                                     : channel->TryPost(result))) {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
        }
    });
}

void AioController::FinishExtraction(const MeshReady& result) {
    const auto& current = model_.Get();
    if (result.ticket_ != mesh_ticket_ || !current.mesh_busy_) {
        return;
    }
    const auto fail = [&] { FinishMesh(MeshReady{.ticket_ = result.ticket_}); };
    const auto bus  = events_.lock();
    if (!bus || !result.version_ || !result.version_->display_ || !current.MeshEditing()) {
        fail();
        return;
    }
    const auto parts = Snapshot(true);
    if (parts.size() != 1 || parts.front().pose_.index_ != current.active_) {
        fail();
        return;
    }
    auto placement    = std::make_shared<SavedTransform>(parts.front().pose_);
    placement->index_ = static_cast<int>(current.objects_.size());
    ModelImport mesh;
    mesh.name_      = SelectedMeshTitle(current) + " · " + Translate("@extract");
    mesh.filename_  = current.filename_;
    mesh.geometry_  = result.version_->display_;
    mesh.extents_   = result.version_->size_;
    mesh.vertices_  = mesh.geometry_->Vertices().size();
    mesh.triangles_ = mesh.geometry_->Indices().size() / 3;

    if (!bus->Publish(PrimitiveAdded{mesh})) {
        fail();
        return;
    }
    if (!bus->Publish(RestoreTransforms{{*placement}})) {
        bus->Publish(TrimDocument{current.objects_.size()});
        fail();
        return;
    }
    auto before = current;
    model_.EndImport(mesh);
    auto state = model_.Get();
    auto& row = state.objects_.back();
    row.version_  = result.version_;
    row.shading_  = before.objects_[before.active_].shading_;
    row.finishes_ = before.objects_[before.active_].finishes_;
    const auto copy = state.scene_.Id(SceneKind::OBJECT, state.active_);
    const auto source = state.scene_.Id(SceneKind::OBJECT, before.active_);
    state.scene_.Move({copy}, source, SceneDrop::AFTER);
    state.parts_.clear();
    state.handle_tool_ = MeshHandle::NONE;
    state.mesh_busy_   = false;
    state.mesh_error_  = false;
    state.subdivision_failed_ = false;
    edit_source_.reset();
    pending_domain_.reset();
    model_.Restore(std::move(state));
    Remember(std::move(before), std::move(mesh), {}, std::move(placement));
    view_->Update(model_.Get());
    bus->Publish(SceneFocus{copy});
}

/**
 * @brief Replace geometry only after the entire worker candidate has succeeded.
 * @param result Version and generation of this window's edit.
 * @param refresh Set false to publish the next brush configuration with the mesh.
 */
void AioController::FinishMesh(const MeshReady& result, bool refresh) {
    if (result.ticket_ != mesh_ticket_ || !model_.Get().mesh_busy_) {
        return;
    }
    mesh_busy_ticket_.Cancel();
    // An unchanged selection has no visible result. Do not remount the toolbar,
    // interrupt hover or reset inspector scrolling just to release a model lock.
    if (!part_active_ && !pending_domain_ && !result.version_ && result.selection_ &&
        model_.Get().MeshEditing() && *result.selection_ == model_.Get().parts_ &&
        !view_->ShowingMeshProgress() && !model_.Get().channel_busy_) {
        auto state = model_.Get();
        state.mesh_busy_ = false;
        model_.Restore(std::move(state));
        edit_source_.reset();
        return;
    }
    const bool deform = part_active_;
    if (part_active_) {
        part_running_ = false;
        if ((!part_commit_ || !result.version_) && !(pending_drag_ && profile_)) {
            if (const auto bus = events_.lock()) {
                const auto width =
                    profile_ && !pending_drag_ ? profile_->amount_.value_or(0.f) : 0.f;
                bus->Publish(PartPreview{result.version_, result.selection_, width});
            }
        }
        if (pending_drag_) {
            const auto next = std::move(*pending_drag_);
            pending_drag_.reset();
            DragParts(next);
            return;
        }
        if (!part_commit_) {
            if (profile_) {
                profile_result_ = result;
            }
            return;
        }
        part_active_ = part_commit_ = false;
    }
    auto before         = model_.Get();
    auto state          = before;
    state.mesh_busy_    = false;
    state.channel_busy_ = false;
    if (state.mode_ == Mode::SCULPT && result.version_ && state.mask_ == 1 &&
        !HasLayer(result.version_, SculptLayer::MASK)) {
        state.mask_ = 0;
    }
    state.mesh_error_         = !result.version_ && !result.selection_;
    state.subdivision_failed_ = result.subdivision_failed_;
    if (result.version_ && result.selection_ && state.handle_tool_ == MeshHandle::KNIFE) {
        state.selection_ = 1;
        state.handle_tool_ = MeshHandle::NONE;
        state.operation_ = 0;
    }
    if (result.selection_) {
        state.parts_ = *result.selection_;
    }
    if (result.version_) {
        if (state.operation_ < 0) {
            state.operation_ = 0;
        }
        auto& item = state.objects_[state.active_];
        state.vertices_ -= item.vertices_;
        state.triangles_ -= item.triangles_;
        item.generator_.reset();
        item.version_ = result.version_;
        if (item.version_->levels_ && state.brush_ == 17) {
            state.ChooseBrush(6);
        }
        item.vertices_  = item.version_->tiles_ ? item.version_->cage_->points_.size()
                                                : item.version_->display_->Vertices().size();
        item.triangles_ = item.version_->tiles_
                              ? item.version_->cage_->corners_.size() -
                                    2 * (item.version_->cage_->offsets_.size() - 1)
                              : item.version_->display_->Indices().size() / 3;
        state.vertices_ += item.vertices_;
        state.triangles_ += item.triangles_;
        // Affine gestures keep the exact existing ids. Topology changes supplied new ids above.
    }
    if (deform && state.ProfileActive() && result.version_) {
        state.bevel_segments_ = profile_segments_;
        state.handle_tool_    = MeshHandle::NONE;
    }
    const bool retryKnife = state.handle_tool_ == MeshHandle::KNIFE && state.mesh_error_;
    if (!retryKnife && (state.parts_.empty() || (deform && state.mesh_error_))) {
        state.handle_tool_ = MeshHandle::NONE;
    }
    model_.Restore(std::move(state));
    auto       source = std::move(edit_source_);
    const auto domain = std::exchange(pending_domain_, std::nullopt);
    if (!model_.Get().mesh_error_) {
        Remember(std::move(before));
    }
    /*
     * A geometry result can replace every component id. Selection-only tasks
     * keep the original cage. Record both actions before the one viewport refresh.
     */
    if (domain && model_.Get().mode_ == Mode::EDIT) {
        ApplyEditTool(*domain, 0, result.version_ ? result.version_->cage_ : std::move(source));
    }
    if (refresh) {
        view_->Update(model_.Get());
    }
    // Rebuild the stroke cache while idle after a remesh or subdivision level change.
    if (model_.Get().mode_ == Mode::SCULPT && result.version_ && !stroke_ &&
        waiting_strokes_.empty()) {
        PrepareSculpt();
    }
}
}
