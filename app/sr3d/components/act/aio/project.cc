/**
 * @file project.cc
 * @brief Isolate project IO, recovery and scene replacement per native window.
 */
#include "c.h"
#include "components/ui/view/x/file-picker-window.h"
#include "components/file-selector/file-selector.h"
#include "components/nerion/scene/geometry.h"
#include <random>

namespace XOS::Sr3d::Detail {
namespace {
namespace fs = std::filesystem;

/** @brief Store unsaved versions separately from imports and named projects. */
fs::path RecoveryFolder() {
    std::error_code ec;
    auto            folder = fs::temp_directory_path(ec);
    if (ec) {
        return {};
    }
    folder /= "Sr3D-Recovery";
    if (!fs::exists(folder, ec)) {
        if (!fs::create_directory(folder, ec)) {
            return {};
        }
        fs::permissions(folder, fs::perms::owner_all, fs::perm_options::replace, ec);
    }
    if (ec || fs::is_symlink(folder, ec) || !fs::is_directory(folder, ec)) {
        return {};
    }
    return folder;
}

fs::path NewBackup() {
    auto root = RecoveryFolder();
    if (root.empty()) {
        return {};
    }
    static std::atomic_uint64_t sequence{};
    return root / ("Session-" +
                   std::to_string(std::chrono::system_clock::now().time_since_epoch().count()) +
                   "-" + std::to_string(sequence++) + ".sr3d");
}
}

void AioController::MarkChanged() {
    auto state = model_.Get();
    state.ClearReview();
    state.file_status_.clear();
    state.project_dirty_ = !replaying_ || history_.Dirty();
    model_.Restore(std::move(state));
    if (model_.Get().project_dirty_) {
        ScheduleBackup();
    } else {
        backup_ticket_.Cancel();
    }
}

void AioController::ScheduleBackup() {
    backup_ticket_.Cancel();
    if (!app_ || !view_) {
        return;
    }
    const auto due = Common::Deadline::Clock::now() + std::chrono::seconds(3);
    backup_ticket_ = app_->GetTaskRunner().TryPostCancelableAt(
        Common::TaskQueue::Task([this, weak = std::weak_ptr<AioView>(view_)] {
            if (!weak.lock() || !model_.Get().project_dirty_) {
                return;
            }
            const auto& state = model_.Get();
            if (state.mesh_busy_ || state.preview_ || state.importing_ || part_active_ ||
                backup_busy_) {
                ScheduleBackup();
                return;
            }
            if (recovery_path_.empty()) {
                recovery_path_ = NewBackup();
            }
            auto project = Snapshot();
            if (project.size() != state.objects_.size() || recovery_path_.empty()) {
                return;
            }
            backup_busy_   = true;
            backup_worker_ = std::jthread([this,
                                           path       = recovery_path_,
                                           project    = std::move(project),
                                           camera     = state.SavedCamera(),
                                           simulation = state.simulation_,
                                           lighting   = state.lighting_,
                                           tree       = state.scene_] {
                static_cast<void>(SaveProject(project, path, lighting, &tree, simulation, camera));
                backup_busy_ = false;
            });
        }),
        due);
}

void AioController::ChooseProject(Command command, AfterSave after) {
    if (model_.Get().importing_ || model_.Get().mesh_busy_) {
        return;
    }
    model_.Apply(Command::DISMISS, 0);
    view_->Update(model_.Get());
    if (command == Command::PROJECT_SAVE && !project_path_.empty()) {
        ProjectFile(command, project_path_, after);
        return;
    }
    const bool open = command == Command::PROJECT_OPEN || command == Command::PROJECT_RECOVER;
    const auto weak = std::weak_ptr<AioView>(view_);
    const auto directory =
        command == Command::PROJECT_RECOVER ? RecoveryFolder() : project_path_.parent_path();
    if (open) {
        FileSelector::Options options;
        options.extensions_ = {"sr3d"};
        options.title_ =
            Translate(command == Command::PROJECT_RECOVER ? "@projectRecover" : "@projectOpen");
        if (directory.is_absolute()) {
            options.initial_directory_ = directory;
        }
        auto file = FileSelector::SelectFile(options);
        if (weak.expired()) {
            return;
        }
        if (file) {
            if (const auto bus = events_.lock()) {
                bus->Publish(OpenInTab{command, std::move(file).GetValue()});
            }
        } else if (file.GetError() != std::errc::operation_canceled) {
            auto state         = model_.Get();
            state.file_status_ = "@projectOpenFailed";
            model_.Restore(std::move(state));
            view_->Update(model_.Get());
        }
        return;
    }
    UI::FilePickerOptions options;
    options.window_.owner_     = host_->GetWindow();
    options.window_.win32_gpu_ = options_.win32_gpu_;
    options.window_.title_     = Translate("@projectAs");
    options.mode_              = UI::FilePickerMode::SAVE_FILE;
    options.extensions_        = {"sr3d"};
    options.directory_         = directory;
    options.filename_ = project_path_.empty() ? fs::path("Sr3D.sr3d") : project_path_.filename();
    auto picker       = UI::FilePickerWindow::Open(
        *app_,
        std::move(options),
        [this, weak, command, after](UI::FilePickerWindow::Result paths) {
            if (!weak.expired() && paths && !paths->empty()) {
                auto path = paths->front();
                path.replace_extension(".sr3d");
                ProjectFile(command, std::move(path), after);
            }
        });
    if (!picker) {
        auto state         = model_.Get();
        state.file_status_ = "@saveFailed";
        model_.Restore(std::move(state));
        view_->Update(model_.Get());
    }
}

void AioController::ProjectFile(Command command, fs::path path, AfterSave after) {
    auto state = model_.Get();
    if (state.mesh_busy_ || state.preview_ || state.importing_) {
        return;
    }
    const bool open    = command == Command::PROJECT_OPEN || command == Command::PROJECT_RECOVER;
    const bool protect = open && state.project_dirty_;
    auto       project = (!open || protect) ? Snapshot() : Project{};
    if ((!open || protect) && project.size() != state.objects_.size()) {
        state.file_status_ = "@saveFailed";
        model_.Restore(std::move(state));
        view_->Update(model_.Get());
        return;
    }
    auto backup         = protect ? NewBackup() : fs::path{};
    state.project_busy_ = state.mesh_busy_ = true;
    state.file_status_                     = open ? "@modelLoading" : "@savingFile";
    model_.Restore(std::move(state));
    view_->Update(model_.Get());
    after_save_  = after;
    mesh_worker_ = std::jthread([weak = events_,
                                 path = std::move(path),
                                 command,
                                 ticket     = ++mesh_ticket_,
                                 project    = std::move(project),
                                 camera     = model_.Get().SavedCamera(),
                                 simulation = model_.Get().simulation_,
                                 lighting   = model_.Get().lighting_,
                                 tree       = model_.Get().scene_,
                                 open,
                                 protect,
                                 backup](std::stop_token stop) {
        GeometryReady done{ticket, command};
        done.path_ = path;
        try {
            if (open) {
                if (auto loaded = LoadProject(
                        path, &done.lighting_, &done.tree_, &done.simulation_, &done.camera_)) {
                    done.project_ = std::make_shared<Project>(std::move(*loaded));
                    done.ok_      = !protect ||
                               (!backup.empty() &&
                                SaveProject(project, backup, lighting, &tree, simulation, camera));
                } else {
                    done.ok_ = false;
                }
            } else {
                done.ok_ = SaveProject(project, path, lighting, &tree, simulation, camera);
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

/**
 * @brief Validate every root before dropping any object from the current scene.
 * @param project Loaded object rows.
 * @param lighting Scene lights and environment.
 * @param tree Loaded hierarchy.
 * @param simulation World settings.
 * @param camera Lens and projection to install in the same update as the new geometry.
 * @return True if the full document was accepted.
 */
bool AioController::InstallProject(
    const Project&      project,
    const Lighting&     lighting,
    const SceneOutline& tree,
    const Simulation&   simulation,
    ProjectCamera       camera) {
    const auto bus = events_.lock();
    if (!bus) {
        return false;
    }
    auto state = model_.Get();
    state.ClearReview();
    state.mode_        = Mode::OBJECT;
    state.lens_        = camera.lens_;
    state.perspective_ = camera.perspective_;
    state.simulation_  = simulation;
    state.lighting_    = lighting;
    state.scene_    = tree;
    state.scene_extra_.clear();
    state.expanded_ = true;
    state.filter_ = 0;
    state.active_light_ = -1;
    state.page_        = Page::OBJECT;
    state.menu_        = Menu::NONE;
    state.tool_        = ViewportTool::SELECT;
    state.handle_tool_ = MeshHandle::NONE;
    state.objects_.clear();
    state.solo_objects_.clear();
    state.selected_objects_.clear();
    state.parts_.clear();
    state.surface_ = {};
    state.filter_ = state.active_ = 0;
    state.vertices_ = state.triangles_ = state.file_bytes_ = 0;
    state.filename_.clear();
    state.mesh_error_ = state.remesh_ = state.repaired_ = false;
    state.tier_ = RenderTier::NORMAL;
    std::vector<ModelImport> meshes;
    RestoreTransforms        poses;
    for (const auto& p : project) {
        const int i    = static_cast<int>(meshes.size());
        auto&     data = meshes.emplace_back();
        if (p.reference_) {
            data       = MakeReference(p.reference_);
            data.name_ = p.name_;
        } else if (p.generator_) {
            data = MakePrimitive(*p.generator_);
        } else if (p.version_) {
            data.geometry_ = p.version_->display_;
            data.extents_  = p.version_->size_;
        }
        if (!data.geometry_ || p.pose_.index_ != i) {
            return false;
        }
        auto& row      = state.objects_.emplace_back();
        row.reference_ = p.reference_;
        row.reference_opacity_ = p.reference_opacity_;
        row.shading_           = p.shading_;
        row.motion_ = p.motion_;
        row.kind_      = p.kind_;
        row.generator_ = p.generator_;
        row.name_      = p.name_;
        row.version_   = p.version_;
        row.finishes_  = p.finishes_;
        row.hidden_    = p.hidden_;
        row.locked_    = p.locked_;
        row.vertices_  = p.reference_ ? 0 : data.geometry_->Vertices().size();
        row.triangles_ = p.reference_ || data.geometry_->IsLine() ? 0 : data.geometry_->Indices().size() / 3;
        state.vertices_ += row.vertices_;
        state.triangles_ += row.triangles_;
        if (p.active_) {
            state.active_ = i;
        }
        if (p.selected_ && !p.hidden_) {
            state.selected_objects_.insert(i);
        }
        poses.values_.push_back(p.pose_);
    }
    if (!state.selected_objects_.empty() && !state.selected_objects_.contains(state.active_)) {
        state.active_ = *state.selected_objects_.begin();
    }
    bus->Publish(TrimDocument{0});
    for (size_t i = 0; i < meshes.size(); ++i) {
        bus->Publish(PrimitiveAdded{meshes[i]});
    }
    model_.Restore(std::move(state));
    view_->Update(model_.Get());
    bus->Publish(poses);
    recovery_path_.clear();
    preparation_worker_.request_stop();
    sculpt_cache_ = std::make_shared<SculptCache>();
    trace_cache_.reset();
    history_.Clear();
    NotifyHistory();
    return true;
}
}
