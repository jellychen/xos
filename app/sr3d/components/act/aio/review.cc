/**
 * @file review.cc
 * @brief Publish immutable workspace inputs and stage candidates for user review.
 */
#include "c.h"
#include "../../module/base/mesh-label.h"
#include "app/sr3d/event/read-cage.h"
#include "app/sr3d/model/world-geometry.h"
#include "app/sr3d/model/local-repair.h"
#include "components/nerion/scene/geometry.h"

namespace XOS::Sr3d::Detail {
Project AioController::Snapshot(bool single, bool visible) const {
    Project     result;
    const auto& state = model_.Get();
    const auto  bus   = events_.lock();
    if (!bus) {
        return {};
    }
    const auto first = single ? std::size_t(state.active_) : 0;
    if (first >= state.objects_.size()) {
        return {};
    }
    const auto end = single ? first + 1 : state.objects_.size();
    for (auto i = first; i < end; ++i) {
        const auto& row = state.objects_[i];
        if ((visible && !state.Visible(int(i))) || ((visible || single) && row.reference_)) {
            continue;
        }
        auto& part              = result.emplace_back();
        part.motion_            = row.motion_;
        part.reference_         = row.reference_;
        part.reference_opacity_ = row.reference_opacity_;
        part.shading_           = row.shading_;
        part.kind_              = row.kind_;
        // Only the export snapshot uses display names. Keep project source names intact.
        part.name_ = visible && state.Single() && int(i) == state.active_ ? SelectedMeshTitle(state)
                                                                          : row.name_;
        part.generator_ = row.generator_;
        part.hidden_    = row.hidden_;
        part.locked_    = row.locked_;
        part.selected_  = state.selected_objects_.contains(int(i));
        part.active_    = int(i) == state.active_;
        part.version_   = row.version_;
        part.finishes_  = row.finishes_;
        bus->Publish(ReadCage{
            int(i),
            [&](auto cage) { part.cage_ = std::move(cage); },
            [&](auto pose, auto world) {
                part.pose_  = pose;
                part.world_ = world;
            }, !single && !visible});
        // Backups must retain the committed mesh while the renderer shows a draft.
        if (part.version_ && part.version_->surface_) part.cage_ = part.version_->cage_;
        if (state.rig_ && part.active_ && rig_source_) part.cage_ = rig_source_;
        if (!part.cage_) {
            return {};
        }
    }
    return result;
}

namespace {

/**
 * @brief Flatten a protected surface in local coordinates for a detached copy only.
 * @param part Private worker snapshot retaining the original world transform.
 * @return True if the displayed geometry has a complete polygon representation.
 */
bool BakeRepairInput(ProjectPart& part) {
    auto local   = part;
    local.world_ = glm::mat4(1.f);
    auto cage    = std::make_shared<Cage>();
    if (!AppendWorld(*cage, local) || cage->corners_.empty()) {
        return false;
    }
    part.cage_ = std::move(cage);
    part.version_.reset();
    part.generator_.reset();
    return true;
}

}

/**
 * @brief Run a single-target inspection or manage a reversible repair candidate.
 * @param command Action delivered through the document event bus.
 */
void AioController::Review(Command command) {
    auto state = model_.Get();
    if (command == Command::INSPECT && state.MeshEditing() && !state.CanInspectSubdivision()) {
        return;
    }
    if (command != Command::AUDIT_COMPARE && command != Command::REPAIR_KEEP_SOURCE) {
        preview_peek_ = {};
    }
    if (command == Command::REPAIR_KEEP_SOURCE) {
        if (state.RepairActive() && state.preview_ && !state.RepairRequiresCopy()) {
            state.keep_repair_source_ = !state.keep_repair_source_;
        }
    } else if (command == Command::AUDIT_CANCEL || command == Command::REPAIR_EXIT) {
        if (command == Command::REPAIR_EXIT) {
            state.LeaveRepair();
        }
        if (state.object_remesh_) {
            remesh_stop_.request_stop();
            state.object_remesh_ = false;
            state.mesh_error_    = false;
            state.remesh_started_ = {};
        } else {
            mesh_worker_.request_stop();
        }
        ++mesh_ticket_;
        state.preview_.reset();
        state.reconstruction_   = {};
        state.preview_original_ = state.mesh_busy_ = state.auditing_ = state.repairing_ =
            state.remesh_                                            = false;
        if (state.report_ && state.report_->candidate_) {
            /*
             * Discarding the preview leaves the source untouched. Retain its verified
             * findings but release the potentially large replacement mesh.
             */
            auto source = std::make_shared<Inspection>(*state.report_);
            source->candidate_.reset();
            source->inferred_faces_.reset();
            source->difference_.reset();
            source->rechecked_.reset();
            source->changed_ = 0;
            state.report_ = std::move(source);
        }
    } else if (command == Command::AUDIT_COMPARE) {
        if (state.preview_) {
            state.preview_original_ = !state.preview_original_;
        }
    } else if (command == Command::AUDIT_APPLY) {
        if (!state.preview_ || !state.CanEdit()) {
            return;
        }
        auto       version  = state.preview_;
        const bool repaired = state.report_ && state.report_->candidate_ == version;
        const auto verified = repaired ? state.report_->rechecked_ : nullptr;
        if (repaired && (!verified || !verified->complete_)) {
            return;
        }
        const bool workspace = state.RepairActive();
        /*
         * Never commit a partial source through the in-place path, including a stale
         * keyboard command arriving after the workspace closed.
         */
        if (repaired && !state.report_->complete_ &&
            (!workspace || !state.report_->VerifiedCleanup())) {
            return;
        }
        if (repaired && workspace && (state.keep_repair_source_ || state.RepairRequiresCopy())) {
            ApplyRepairCopy();
            return;
        }
        state.ClearReview();
        state.remesh_ = false;
        state.parts_.clear();
        state.mesh_busy_ = true;
        model_.Restore(std::move(state));
        FinishMesh({mesh_ticket_, version, {}});
        if (repaired && model_.Get().CanEdit() &&
            model_.Get().objects_[model_.Get().active_].version_ == version) {
            auto checked              = model_.Get();
            checked.report_           = verified;
            checked.repair_workspace_ = workspace;
            checked.repair_applied_   = workspace;
            model_.Restore(std::move(checked));
        }
    } else if (command == Command::AUDIT_CAP) {
        state.cap_open_       = !state.cap_open_;
        state.repair_failed_  = false;
        state.reconstruction_ = {};
    } else {
        if (!state.CanEdit() || state.HasSurface() || state.mesh_busy_) {
            return;
        }
        const bool voxel   = command == Command::REMESH;
        const bool preview = command == Command::REPAIR_PREVIEW;
        const bool cleanup = preview && state.report_ && state.report_->CanCleanCollapsed();
        if (preview) {
            if (!state.RepairActive() || !state.report_ || (!state.report_->complete_ && !cleanup) ||
                state.report_->clean_ || state.preview_) {
                return;
            }
            if (state.repair_plan_.scope_ != RepairPlan::Scope::ALL && !state.PatchCount()) {
                return;
            }
            command = Command::AUDIT_REPAIR;
        }
        if ((voxel && state.mode_ != Mode::SCULPT) ||
            ((voxel || (!preview && command == Command::AUDIT_REPAIR)) && state.HasSculptLevels())) {
            return;
        }
        auto parts = Snapshot(true);
        if (parts.empty()) {
            return;
        }
        /*
         * Snapshot the unchanged mesh before leaving its workspace. Undo restores
         * component selection, without replaying a rejected operation or the audit.
         */
        const bool fromSculpt = state.mode_ == Mode::SCULPT;
        if (command == Command::INSPECT && (fromSculpt || state.CanInspectSubdivision())) {
            model_.Apply(Command::MODE, int(Mode::OBJECT));
            Remember(std::move(state));
            state                = model_.Get();
            state.sculpt_review_ = fromSculpt;
        }
        if (!voxel && state.mode_ == Mode::OBJECT) {
            state.repair_workspace_ = true;
            state.repair_applied_   = false;
        }
        // The draft shares the source coordinate frame. Preserve the selected opening
        // and camera until the user commits, cancels the locator or leaves repair.
        if (!preview) {
            state.repair_plan_ = {};
            state.LeaveFinding();
        }
        const auto pitch        = kVoxelSizes[state.voxel_];
        state.menu_             = Menu::NONE;
        state.mesh_busy_        = true;
        state.remesh_           = voxel;
        state.auditing_         = !voxel;
        state.repairing_        = command == Command::AUDIT_REPAIR;
        state.preview_original_ = state.mesh_error_ = state.repair_failed_ = false;
        state.reconstruction_                                              = {};
        if (!state.repairing_) {
            state.report_.reset();
        }
        mesh_worker_ = std::jthread([weak   = events_,
                                     part   = std::move(parts.front()),
                                     ticket = ++mesh_ticket_,
                                     cap    = preview || state.cap_open_,
                                     bake   = preview && !cleanup && state.RepairRequiresCopy(),
                                     plan   = state.repair_plan_,
                                     source = preview ? state.report_ : nullptr,
                                     current = state.ActiveOpening(),
                                     solid  = state.voxel_solid_,
                                     command,
                                     pitch,
                                     cleanup,
                                     voxel](std::stop_token stop) mutable {
            GeometryReady done{ticket, command, part.pose_.index_};
            try {
                if (voxel) {
                    done.reconstruction_ = Reconstruct(part, pitch, true, stop, solid);
                } else if (cleanup) {
                    done.inspection_ = std::make_shared<Inspection>(
                        PreviewCleanup(part, *source, stop));
                } else if (!bake || BakeRepairInput(part)) {
                    const bool local = source && plan.scope_ != RepairPlan::Scope::ALL;
                    done.inspection_ = std::make_shared<Inspection>(
                        local ? PatchOpenings(part, *source, plan, current, stop)
                              : InspectPart(part, command == Command::AUDIT_REPAIR, cap, stop));
                }
            } catch (const std::exception&) {
            }
            while (!stop.stop_requested()) {
                auto bus = weak.lock();
                if (!bus || bus->TryPost(done)) {
                    break;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(16));
            }
        });
    }
    if (command != Command::AUDIT_APPLY) {
        model_.Restore(std::move(state));
    }
    view_->Update(model_.Get());
}

void AioController::ReceiveGeometry(const GeometryReady& done) {
    if (done.ticket_ != mesh_ticket_ || !view_) {
        return;
    }
    auto state = model_.Get();
    if (done.command_ == Command::SOLID_TO_MESH) {
        if (!state.converting_solid_) {
            return;
        }
        const bool current = state.active_ == done.object_ && state.CanEdit() &&
                             state.objects_[state.active_].version_ == converting_source_;
        converting_source_.reset();
        state.converting_solid_ = false;
        state.solid_failed_ = current && !done.reconstruction_.candidate_;
        if (!current || state.solid_failed_) {
            state.mesh_busy_ = false;
            model_.Restore(std::move(state));
            view_->Update(model_.Get());
            return;
        }
        state.ClearReview();
        state.parts_.clear();
        state.surface_ = {};
        model_.Restore(std::move(state));
        FinishMesh({done.ticket_, done.reconstruction_.candidate_, {}});
        return;
    }
    if (done.command_ == Command::SURFACE_EXPORT && state.project_busy_) {
        state.project_busy_ = state.mesh_busy_ = false;
        state.file_status_ = done.ok_ ? "@fileSaved" : "@cadExportError";
        model_.Restore(std::move(state));
        view_->Update(model_.Get());
        return;
    }
    if (done.command_ == Command::IBL_LOAD && state.project_busy_) {
        state.project_busy_ = state.mesh_busy_ = false;
        state.file_status_ = done.ok_ ? "" : "@hdrError";
        if (done.ok_ && done.lighting_.panorama_) {
            auto before = state;
            state.lighting_.panorama_ = done.lighting_.panorama_;
            state.lighting_.enabled_ = state.lighting_.ibl_on_ = true;
            state.lighting_.ibl_color_ = 0xffffff;
            model_.Restore(std::move(state));
            Remember(std::move(before));
        } else {
            model_.Restore(std::move(state));
        }
        view_->Update(model_.Get());
        return;
    }
    if (state.project_busy_) {
        state.project_busy_ = state.mesh_busy_ = false;
        model_.Restore(std::move(state));
        const auto after = std::exchange(after_save_, AfterSave::KEEP);
        bool       ok    = done.ok_;
        if (done.project_ && ok) {
            ok = InstallProject(
                *done.project_, done.lighting_, done.tree_, done.simulation_, done.camera_);
        }
        state = model_.Get();
        if (ok) {
            const auto name = done.path_.filename().u8string();
            state.project_name_.assign(name.begin(), name.end());
            history_.MarkSaved(done.command_ == Command::PROJECT_RECOVER);
            state.project_dirty_ = history_.Dirty();
            project_path_        = state.project_dirty_ ? std::filesystem::path{} : done.path_;
            state.file_status_   = done.project_ ? "" : "@fileSaved";
            status_ticket_.Cancel();
            if (!done.project_ && after != AfterSave::KEEP) {
                if (const auto bus = events_.lock()) {
                    static_cast<void>(
                        bus->TryPost(CloseSavedTab{after == AfterSave::CLOSE_WINDOW}));
                }
            } else if (!done.project_) {
                const auto due = Common::Deadline::Clock::now() + std::chrono::seconds(2);
                status_ticket_ = app_->GetTaskRunner().TryPostCancelableAt(
                    Common::TaskQueue::Task([this, weak = std::weak_ptr<AioView>(view_)] {
                        if (!weak.lock() || model_.Get().file_status_ != "@fileSaved") {
                            return;
                        }
                        auto refreshed = model_.Get();
                        refreshed.file_status_.clear();
                        model_.Restore(std::move(refreshed));
                        if (!stroke_ && !part_active_) {
                            view_->Update(model_.Get());
                        }
                    }),
                    due);
            }
        } else {
            const bool opening =
                done.command_ == Command::PROJECT_OPEN || done.command_ == Command::PROJECT_RECOVER;
            state.file_status_ = opening ? "@projectOpenFailed" : "@saveFailed";
        }
    } else {
        if (!state.mesh_busy_ || state.active_ != done.object_) {
            return;
        }
        state.mesh_busy_ = state.auditing_ = state.repairing_ = false;
        state.reconstruction_                                 = done.reconstruction_;
        if (done.command_ == Command::REMESH_PREVIEW) {
            state.preview_    = done.reconstruction_.candidate_;
            state.mesh_error_ = !state.preview_;
            state.remesh_     = false;
            model_.Restore(std::move(state));
            view_->Update(model_.Get());
            return;
        }
        state.report_ = done.inspection_;
        if (done.command_ == Command::REMESH) {
            state.preview_    = done.reconstruction_.candidate_;
            state.mesh_error_ = !state.preview_;
            state.remesh_     = state.mesh_error_;
        } else {
            if (!state.report_) {
                state.report_ = std::make_shared<Inspection>();
            }
            state.preview_       = state.report_->candidate_;
            state.repair_failed_ = done.command_ == Command::AUDIT_REPAIR && !state.preview_;
            if (state.finding_row_ >= 0 &&
                state.finding_index_ >= state.report_->Sites(state.finding_row_).size()) {
                state.LeaveFinding();
            }
        }
    }
    model_.Restore(std::move(state));
    view_->Update(model_.Get());
}
}
