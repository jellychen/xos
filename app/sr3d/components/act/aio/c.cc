/**
 * @file c.cc
 * @brief Bind input, GPU startup and owned dialogs to the main workspace.
 */

#include "app/sr3d/event/appearance.h"
#include "app/sr3d/event/extracted-faces.h"
#include "app/sr3d/event/knife-control.h"
#include "app/sr3d/model/sculpt-channels.h"
#include "c.h"
#include "scene-clipboard.h"
#include "selection-key.h"
#include "app/sr3d/event/frame-view.h"
#include "components/nerion/tracer/tracer.h"
#include "app/sr3d/event/timeline.h"
#include "app/sr3d/event/transform.h"
#include "app/sr3d/event/trace-session.h"
#include "app/sr3d/event/trace-output.h"
#include "../../module/tool-hint/v.h"
#include "../../module/menu-layer/v.h"
#include "../../module/tool-rail/m.h"
#include "components/file-selector/file-selector.h"
#include "app/sr3d/event/action.h"
#include "app/sr3d/event/light-frame.h"
#include "app/sr3d/event/light-placement.h"
#include "app/sr3d/event/finish-preview.h"
#include "app/sr3d/event/light-preview.h"
#include "app/sr3d/event/lens-edit.h"
#include "app/sr3d/event/place-on-bed.h"
#include "app/sr3d/event/primitive.h"
#include "../../module/inspection-scan/v.h"
#include "common/thread/sequenced-task-runner.h"
#include "../host/navigation.h"
#include "../../../platform/platform.h"
#include "../../res/assets.h"
#include "../../res/languages.h"
#include "components/ui/backend/key-event.h"
#include "components/ui/intl/localization-manager.h"
#include <array>
#include <algorithm>
#include <iostream>
#include <utility>

namespace XOS::Sr3d::Detail {

void AioController::Initialize(
    UI::Application&                        app,
    const UI::WindowOptions&                options,
    const std::shared_ptr<UI::ElementHost>& host,
    bool                                    sample) {
    host_             = host;
    const auto window = host->GetWindow();
    app_              = &app;
    options_          = options;
    model_.Configure(
        window->GetAppearance().client_title_bar_required_,
        !window->GetAppearance().reduced_motion_);
    InitializeEnvironment();
    const auto events = std::make_shared<WindowEvents>(app.GetTaskRunner());
    auto       commands =
        ListenActions(*events, [this](Command command, int value) { Handle(command, value); });
    if (!sample) {
        auto state = model_.Get();
        state.objects_.clear();
        state.scene_.rows_.clear();
        state.selected_objects_.clear();
        state.vertices_ = state.triangles_ = state.file_bytes_ = 0;
        model_.Restore(std::move(state));
    }
    view_   = std::make_shared<AioView>(model_.Get(), events, window);
    events_ = events;
    if (auto parts = Snapshot(true); !parts.empty()) {
        auto        state           = model_.Get();
        const auto& cage            = *parts.front().cage_;
        state.objects_[0].vertices_ = state.vertices_ = cage.points_.size();
        state.objects_[0].triangles_ = state.triangles_ = cage.corners_.size() / 3;
        model_.Restore(std::move(state));
        view_->Update(model_.Get());
    }
    history_.Clear();
    subscriptions_.push_back(events->Subscribe<SurfacePick>([this](const auto& hit) { PickSurface(hit); }));
    subscriptions_.push_back(events->Subscribe<SurfaceReady>([this](const auto& result) { FinishSurface(result); }));
    subscriptions_.push_back(events->Subscribe<RigRequest>([this](const RigRequest& input) {
        SubmitRig(input);
    }));
    subscriptions_.push_back(events->Subscribe<TraceSession>([this](const TraceSession& session) {
        if (!trace_cache_) {
            trace_cache_ = Nerion::Tracer::CreateCache();
        }
        session.cache_ = trace_cache_;
        session.runner_ = app_->GetTaskRunner();
    }));
    auto paneHistory = events->Subscribe<PaneItem>([this](const PaneItem& item) { Record(item); });
    auto cameraHistory =
        events->Subscribe<CameraItem>([this](const CameraItem& item) { if (model_.Get().RecordOrbit()) Record(item); });
    subscriptions_.push_back(events->Subscribe<LensEdit>([this](const LensEdit& edit) {
        const auto& current = model_.Get();
        if (!current.LensReady() ||
            current.ViewLens() != edit.before_ || edit.after_ == edit.before_ || !edit.after_.Valid()) {
            return;
        }
        if (current.SurfaceEditing()) {
            auto next = current;
            next.surface_.view_.lens_ = edit.after_;
            model_.Restore(std::move(next));
            view_->Update(model_.Get());
            return;
        }
        if (current.mode_ != Mode::RENDER) return;
        auto before = current;
        auto next   = current;
        next.lens_  = edit.after_;
        model_.Restore(std::move(next));
        Remember(std::move(before));
        view_->Update(model_.Get());
    }));
    auto transformHistory =
        events->Subscribe<TransformItem>([this](const TransformItem& item) { Record(item); });
    subscriptions_.push_back(events->Subscribe<EditMotion>([this](const EditMotion& edit) {
        auto before = model_.Get();
        if (!before.ViewportReady()) return;
        auto next = before;
        const auto editable = [&](int i) {
            return next.Movable(i) && !std::as_const(next.objects_)[i].reference_;
        };
        if (edit.range_) {
            if (!edit.range_->Valid()) return;
            next.simulation_.range_ = *edit.range_;
        }
        for (const auto& [i, easing] : edit.easing_) {
            if (!editable(i) || easing > Easing::HOLD || next.objects_[i].motion_.Baked()) return;
            next.objects_[i].motion_.easing_ = easing;
        }
        for (const auto& [i, curves] : edit.curves_) {
            if (!editable(i) || next.objects_[i].motion_.Baked() ||
                !curves || !curves->Valid() || edit.tracks_.contains(i)) return;
            next.objects_[i].motion_.SetCurves(curves);
        }
        for (const auto& [i, bake] : edit.bakes_) {
            if (!editable(i)) return;
            auto& m = next.objects_[i].motion_;
            if (bake && (!m.enabled_ || m.body_ != 0 || bake->empty() ||
                         bake->size() > kLastFrame + 1)) return;
            m.baked_ = bake;
        }
        for (const auto& [i, keys] : edit.tracks_) {
            if (!editable(i) || next.objects_[i].motion_.Baked()) return;
            if (next.objects_[i].motion_.curves_) return;
            auto& track = next.objects_[i].motion_.keys_;
            if (track && *track == keys) continue;
            track = keys.empty() ? nullptr : std::make_shared<const MotionKeys>(keys);
        }
        if (before.objects_ == next.objects_ && before.simulation_ == next.simulation_) return;
        model_.Restore(std::move(next));
        Remember(std::move(before));
        view_->Update(model_.Get());
    }));
    auto geometry = events->Subscribe<GeometryReady>(
        [this](const GeometryReady& result) { ReceiveGeometry(result); });
    subscriptions_.push_back(events->Subscribe<LightPlacement>([this](const LightPlacement& edit) {
        const auto& current = model_.Get();
        if (!current.LightsReady() || edit.index_ < 0 ||
            std::size_t(edit.index_) >= current.lighting_.lamps_.size() ||
            !current.LampSelected() || current.active_light_ != edit.index_ ||
            current.lighting_.lamps_[edit.index_] != edit.before_ || edit.before_ == edit.after_) {
            return;
        }
        auto before = current;
        auto state = current;
        state.lighting_.lamps_[edit.index_] = edit.after_;
        model_.Restore(std::move(state));
        Remember(std::move(before));
        view_->Update(model_.Get());
    }));
    subscriptions_.push_back(events->Subscribe<QueryScenePaste>([this](const QueryScenePaste& query) {
        if (scene_clipboard_ && model_.Get().lighting_.lamps_.size() +
                scene_clipboard_->lamps_.size() <= Lighting::kLimit) {
            query.available_();
        }
    }));
    subscriptions_.push_back(events->Subscribe<SceneRequest>(
        [this](const SceneRequest& request) { ManageScene(request); }));
    auto selection = events->Subscribe<ObjectSelection>([this](const ObjectSelection& change) {
        auto before = model_.Get();
        if (before.rig_ || before.mesh_busy_ || before.preview_ || before.RepairActive()) {
            return;
        }
        if (model_.Select(change)) {
            Remember(std::move(before));
            view_->Update(model_.Get());
        }
    });
    /*
     * Numeric previews update a single mesh and its fields. Persist the new
     * parameters without rebuilding the workspace on each pointer sample.
     */
    auto generator = events->Subscribe<PrimitiveEdit>(
        [this, pending = std::optional<State>{}, target = -1](const PrimitiveEdit& edit) mutable {
            using Phase       = TransformChanged::Phase;
            const auto& state = model_.Get();
            if (state.objects_.empty()) {
                pending.reset();
                return;
            }
            const auto& item = state.objects_[state.active_];
            const auto  bus  = events_.lock();
            if (!bus || state.mesh_busy_ || state.preview_ || !state.Single() ||
                state.active_ != edit.object_ || !item.generator_ || item.locked_ ||
                state.mode_ != Mode::OBJECT) {
                pending.reset();
                return;
            }
            if (target != edit.object_) {
                pending.reset();
                target = edit.object_;
            }
            if (edit.phase_ == Phase::COMMIT) {
                if (pending) {
                    Remember(std::move(*pending));
                    pending.reset();
                    view_->Update(model_.Get());
                }
                return;
            }
            auto next = *item.generator_;
            if (edit.phase_ == Phase::CANCEL) {
                if (!pending) {
                    return;
                }
                next = *pending->objects_[target].generator_;
                pending.reset();
            } else {
                if (!next.Set(edit.field_, edit.value_) || next == *item.generator_) {
                    return;
                }
                if (!pending) {
                    pending = state;
                }
            }
            auto mesh = MakePrimitive(next);
            if (mesh.geometry_) {
                model_.Revise(next, mesh);
                bus->Publish(PrimitiveRebuilt{edit.object_, next, std::move(mesh)});
            }
        });
    auto brushIndex = events->Subscribe<ReadSculptProbe>([this](const ReadSculptProbe& request) {
        if (model_.Get().mesh_busy_ || !request.cage_ ||
            (prepared_.valid() &&
             prepared_.wait_for(std::chrono::seconds(0)) != std::future_status::ready)) {
            return;
        }
        if (sculpt_cache_->Matches(request.cage_, request.version_)) {
            request.reply_(FreezeProbe(*sculpt_cache_));
        } else if (sculpt_cache_->session_ || sculpt_cache_->source_.lock() != request.cage_) {
            // History or an adaptive stroke may have changed the active surface.
            // A failed preparation remembers its cage to avoid retrying on every move.
            PrepareSculpt();
        }
    });
    auto stroke =
        events->Subscribe<SculptInput>([this](const SculptInput& input) { SculptPointer(input); });
    auto prepared = events->Subscribe<SculptPrepared>([this](const SculptPrepared& event) {
        const auto& state = model_.Get();
        if (state.mode_ != Mode::SCULPT || !state.CanEdit() || state.mesh_busy_ ||
            state.preview_ || stroke_) {
            return;
        }
        const auto original = event.original_.lock();
        const auto baseline = event.baseline_.lock();
        if (original && baseline && state.objects_[state.active_].version_ == original) {
            if (auto channel = events_.lock()) {
                channel->Publish(PartPreview{baseline});
            }
        }
    });
    auto sculptFrame =
        events->Subscribe<SculptFrame>([this](const SculptFrame& frame) { ReceiveSculpt(frame); });
    auto motion = events->Subscribe<PartDrag>([this](const PartDrag& drag) { OnHandle(drag); });
    subscriptions_.push_back(events->Subscribe<MirrorFrame>(
        [this](const MirrorFrame& frame) { ReceiveMirror(frame); }));
    auto parts  = events->Subscribe<PartPick>([this](const PartPick& pick) { PickParts(pick); });
    auto ready =
        events->Subscribe<MeshReady>([this](const MeshReady& result) { FinishMesh(result); });
    subscriptions_.push_back(events->Subscribe<ExtractedFaces>(
        [this](const ExtractedFaces& patch) { FinishExtraction(patch.result_); }));
    auto imports = events->Subscribe<ModelImport>([this](const ModelImport& result) {
        if (!host_ || host_->GetWindow()->IsClosed()) {
            return;
        }
        auto before = model_.Get();
        const bool first = before.objects_.empty() && result.geometry_ && !result.reference_;
        model_.EndImport(result);
        if (result.geometry_) {
            scan_ticket_.Cancel();
            if (const auto bus = events_.lock()) {
                bus->Publish(ModelOpened{result});
                Remember(std::move(before), result);
            }
        } else {
            std::cerr << "Model import failed: " << result.error_ << '\n';
        }
        view_->Update(model_.Get());
        if (first) {
            if (auto bus = events_.lock()) {
                bus->Publish(FrameView{.initial_text_ = bool(result.exact_),
                                       .first_mesh_ = !result.exact_});
            }
        }
    });
    subscriptions_.push_back(std::move(commands));
    subscriptions_.push_back(std::move(paneHistory));
    subscriptions_.push_back(std::move(cameraHistory));
    subscriptions_.push_back(std::move(transformHistory));
    subscriptions_.push_back(std::move(geometry));
    subscriptions_.push_back(std::move(selection));
    subscriptions_.push_back(std::move(generator));
    subscriptions_.push_back(std::move(brushIndex));
    subscriptions_.push_back(std::move(stroke));
    subscriptions_.push_back(std::move(prepared));
    subscriptions_.push_back(std::move(sculptFrame));
    subscriptions_.push_back(std::move(motion));
    subscriptions_.push_back(std::move(parts));
    subscriptions_.push_back(std::move(ready));
    subscriptions_.push_back(std::move(imports));
}

/**
 * @brief Restore the result on key release or focus loss, including release over a popup.
 * @return Whether the release restored the candidate.
 */
bool AioController::EndPreviewPeek() {
    if (!preview_peek_.End(model_.Get())) {
        return false;
    }
    view_->Publisher()(Command::AUDIT_COMPARE, 0);
    return true;
}

void AioController::CancelShortcut() {
    if (model_.Get().rig_) view_->CancelRigTransform();
    EndPreviewPeek();
    solo_down_ = invert_down_ = remove_down_ = false;
    xray_down_                = false;
    mask_down_                = false;
    previous_brush_down_      = false;
    if (stroke_) {
        SculptPointer({SculptInput::Phase::CANCEL});
    }
    view_->Transport().Stop();
    view_->ViewWheel().Cancel();
    view_->Adjust().Cancel(true);
    view_->Shelf().Close();
    view_->HoldSmooth(false, model_.Get());
}

std::string AioController::DocumentTitle() const {
    const auto& state = model_.Get();
    if (!alias_.empty()) {
        return alias_;
    }
    if (!state.project_name_.empty()) {
        return state.project_name_;
    }
    if (!state.filename_.empty()) {
        return state.filename_;
    }
    return blank_number_ ? Translate("@untitledScene") + " " + std::to_string(blank_number_)
                         : "Cloud Dragon.3mf";
}

bool AioController::Shortcut(const UI::KeyEvent& key) {
    if (model_.Get().rig_) return RigShortcut(key);
    // Re-evaluate from the gesture source even when the pointer is stationary.
    if ((key.symbol_ == 0xffe1 || key.symbol_ == 0xffe2) && face_preview_ &&
        part_active_ && !part_commit_) {
        if (face_preview_->individual_ != key.pressed_) {
            face_preview_->individual_ = key.pressed_;
            DragParts(*face_preview_);
        }
        return true;
    }
    if (!key.pressed_ && key.symbol_ == ' ' && EndPreviewPeek()) {
        return true;
    }
    const bool slash  = key.symbol_ == '/' || key.symbol_ == 0xffaf;
    const bool invert = key.symbol_ == 'i' || key.symbol_ == 'I';
    if (!key.pressed_ && IsRemovalKey(key.symbol_)) {
        remove_down_ = false;
    }
    if (!key.pressed_ && slash) {
        solo_down_ = false;
    }
    if (!key.pressed_ && invert) {
        invert_down_ = false;
    }
    const bool previousBrush = key.symbol_ == 'b' || key.symbol_ == 'B';
    if (!key.pressed_ && previousBrush) {
        previous_brush_down_ = false;
    }
    if (!key.pressed_ && (key.symbol_ == 'm' || key.symbol_ == 'M')) {
        mask_down_ = false;
    }
    if (!key.pressed_ && (key.symbol_ == 'z' || key.symbol_ == 'Z' || !key.alt_)) {
        xray_down_ = false;
    }
    if (key.pressed_ && model_.Get().menu_ != Menu::NONE) {
        if (host_->QueryTextInputState(UI::TextInputQuery::SUMMARY).enabled_) {
            return false;
        }
        const auto menu = model_.Get().menu_;
        if (key.symbol_ == 27 || key.symbol_ == 0xff1b) {
            view_->Publisher()(Command::DISMISS, 0);
        } else if (menu == Menu::LAMP_TINT || menu == Menu::AMBIENT_TINT ||
                   menu == Menu::FINISH_TINT) {
            // Let the native picker consume editing commands without running canvas tools.
            return false;
        } else {
            NavigateMenu(*host_, key);
        }
        return true;
    }
    if (view_->Shelf().IsVisible()) return view_->Shelf().HandleKey(key);
    if (view_->Adjust().HandleKey(key)) {
        return true;
    }
    if ((key.symbol_ == 0xffe1 || key.symbol_ == 0xffe2) && model_.Get().mode_ == Mode::SCULPT) {
        if (key.pressed_ && host_->QueryTextInputState(UI::TextInputQuery::SUMMARY).enabled_) {
            return false;
        }
        view_->HoldSmooth(key.pressed_, BrushState());
        return true;
    }
    if (key.pressed_ && host_->QueryTextInputState(UI::TextInputQuery::SUMMARY).enabled_) {
        return false;
    }
    if (model_.Get().SurfaceEditing() && key.pressed_ && SurfaceKey(key)) return true;
    if (key.symbol_ == ' ' && !key.control_ && !key.super_ && !key.alt_ &&
        PreviewPeek::Available(model_.Get())) {
        if (key.pressed_ && preview_peek_.Begin(model_.Get())) {
            view_->Publisher()(Command::AUDIT_COMPARE, 0);
        }
        return true;
    }
    if (key.pressed_ && (key.control_ || key.super_) && !key.alt_ &&
        (key.symbol_ == 's' || key.symbol_ == 'S')) {
        view_->Publisher()(key.shift_ ? Command::PROJECT_SAVE_AS : Command::PROJECT_SAVE, 0);
        return true;
    }
    if (key.pressed_ && (key.control_ || key.super_) && !key.alt_ &&
        (key.symbol_ == 'o' || key.symbol_ == 'O') && model_.Get().mode_ == Mode::OBJECT &&
        model_.Get().page_ == Page::OBJECT) {
        view_->Publisher()(key.shift_ ? Command::PROJECT_OPEN : Command::IMPORT_MODEL, 0);
        return true;
    }
    if ((key.symbol_ == 0xffe1 || key.symbol_ == 0xffe2) &&
        model_.Get().handle_tool_ == MeshHandle::LOOP_CUT) {
        if (const auto bus = events_.lock()) {
            bus->Publish(CutPreview{model_.Get().bevel_segments_, key.pressed_});
        }
        return true;
    }
    const auto& comparison = model_.Get();
    if (key.pressed_ && !key.control_ && !key.super_ && !key.alt_ &&
        comparison.object_remesh_ && comparison.preview_ && comparison.remesh_view_ == 1 &&
        comparison.menu_ == Menu::NONE) {
        const bool left  = key.symbol_ == 0xff51 || key.symbol_ == 0xf702;
        const bool right = key.symbol_ == 0xff53 || key.symbol_ == 0xf703;
        if (left || right) {
            const int step = key.shift_ ? 50 : 10;
            view_->Publisher()(Command::REMESH_SPLIT, comparison.remesh_split_ + (left ? -step : step));
            return true;
        }
    }
    if (key.pressed_ && !key.control_ && !key.super_ && !key.alt_ && !key.shift_ &&
        model_.Get().menu_ == Menu::NONE && !model_.Get().Findings().empty()) {
        switch (key.symbol_) {
        case 0xff51:
        case 0xf702: view_->Publisher()(Command::AUDIT_STEP, -1); return true;
        case 0xff53:
        case 0xf703: view_->Publisher()(Command::AUDIT_STEP, 1); return true;
        case 0xff1b:
        case 27:     view_->Publisher()(Command::AUDIT_FOCUS, -1); return true;
        default:     break;
        }
    }
    if (key.pressed_ && BrushState().SculptSurface()) {
        const bool drawing = stroke_ &&
            !(waiting_strokes_.empty() ? stroke_ : waiting_strokes_.back())->Closed();
        if (drawing && (key.symbol_ == 27 || key.symbol_ == 0xff1b)) {
            SculptPointer({SculptInput::Phase::CANCEL});
            return true;
        }
        if (!key.alt_ && !key.control_ && !key.super_) {
            if (key.symbol_ == ' ' && !key.shift_) {
                if (!drawing) view_->BrowseBrushes(BrushState());
                return true;
            }
            const bool smaller = key.symbol_ == '[' || key.symbol_ == '{';
            if (smaller || key.symbol_ == ']' || key.symbol_ == '}') {
                const auto& state = BrushState();
                if (!drawing && !state.channel_busy_ && !(state.brush_ == 37 && state.mask_shape_)) {
                    const bool strength = key.shift_;
                    const int value = strength ? state.strength_ : state.radius_;
                    const int step = strength ? 5 : std::max(1, (value + 5) / 10);
                    const int next = std::clamp(value + (smaller ? -step : step),
                                               strength ? 0 : 1, strength ? 100 : 180);
                    if (next != value) view_->Publisher()(
                        strength ? Command::BRUSH_STRENGTH : Command::BRUSH_RADIUS, next);
                }
                return true;
            }
        }
    }
    if (view_->Transport().Shortcut(key)) return true;
    if (model_.Get().MeshEditing() && (key.symbol_ == 'q' || key.symbol_ == 'Q')) {
        const auto runner = app_->GetTaskRunner();
        if (view_->ViewWheel().HandleKey(key, &runner)) {
            return true;
        }
    } else if (view_->ViewWheel().HandleKey(key)) {
        return true;
    }
    /*
     * Mask operations use the same per-document channel transaction as the
     * inspector. Suppress repeats until key-up, including while the worker runs.
     */
    if (key.pressed_ && model_.Get().SculptSurface() && !key.shift_ &&
        model_.Get().menu_ == Menu::NONE) {
        const auto& state = model_.Get();
        const bool clear = key.alt_ && !key.control_ && !key.super_ &&
                           (key.symbol_ == 'm' || key.symbol_ == 'M');
        if (clear || (invert && !key.alt_)) {
            auto& down = clear ? mask_down_ : invert_down_;
            if (down) {
                return true;
            }
            down = true;
            if (state.mesh_busy_ ||
                (clear && !HasLayer(state.objects_[state.active_].version_, SculptLayer::MASK))) {
                return true;
            }
            const auto edit = clear ? ChannelEdit::CLEAR_MASK : ChannelEdit::INVERT_MASK;
            view_->Publisher()(Command::SCULPT_CHANNEL, static_cast<int>(edit));
            return true;
        }
    }
    if (key.pressed_ && (key.control_ || key.super_) && !key.alt_ &&
        (key.symbol_ == 'z' || key.symbol_ == 'Z' || key.symbol_ == 'y' || key.symbol_ == 'Y')) {
        const bool redo = key.shift_ || key.symbol_ == 'y' || key.symbol_ == 'Y';
        view_->Publisher()(Command::VIEW_HISTORY, redo ? 1 : 0);
        return true;
    }
    if (key.pressed_ && !key.control_ && !key.super_ && !key.shift_ && !key.alt_ &&
        model_.Get().menu_ == Menu::NONE && CanOrbit(model_.Get().page_)) {
        if (model_.Get().SculptSurface() && previousBrush) {
            const auto& state  = BrushState();
            const int   target = state.PreviousBrush();
            if (!previous_brush_down_ && (!state.mesh_busy_ || stroke_) &&
                !state.preview_ && target >= 0) {
                view_->Publisher()(Command::BRUSH, target);
            }
            previous_brush_down_ = true;
            return true;
        }
        if (model_.Get().SculptSurface() && (key.symbol_ == 'm' || key.symbol_ == 'M')) {
            if (!mask_down_) {
                mask_down_ = true;
                view_->Publisher()(Command::TOGGLE_MASK, 0);
            }
            return true;
        }
        if (const auto tool = RailShortcut(model_.Get(), key.symbol_)) {
            if (*tool != model_.Get().tool_ || model_.Get().handle_tool_ != MeshHandle::NONE) {
                view_->Publisher()(Command::TOOL, static_cast<int>(*tool));
            }
            return true;
        }
        const bool all = key.symbol_ == 0xff50 || key.symbol_ == 0xf729;
        const bool focus =
            key.symbol_ == '.' || key.symbol_ == 0xffae ||
            ((key.symbol_ == 'f' || key.symbol_ == 'F') &&
             (model_.Get().ObjectViewport() || model_.Get().mode_ == Mode::EDIT));
        if (all || focus) {
            const bool frameAll = all || !ActionsForViewport(model_.Get()).selected_;
            view_->Publisher()(Command::VIEW_FRAME, frameAll ? 1 : 0);
            return true;
        }
    }
    if (key.pressed_ && model_.Get().MeshEditing() && model_.Get().menu_ == Menu::NONE &&
        !key.control_ && !key.super_ && !key.alt_ && !key.shift_ && !mirror_) {
        const auto symbol = key.symbol_;
        if (symbol == '4' || symbol == 'k' || symbol == 'K') {
            view_->Publisher()(Command::MESH_HANDLE, static_cast<int>(MeshHandle::KNIFE));
            return true;
        }
        if (model_.Get().handle_tool_ == MeshHandle::KNIFE) {
            if (symbol == 13 || symbol == 0xff0d || symbol == 0xff8d) {
                view_->Publisher()(Command::KNIFE_COMMIT, 0);
                return true;
            }
            if (symbol == 8 || symbol == 127 || symbol == 0xff08 || symbol == 0xffff) {
                view_->Publisher()(Command::KNIFE_BACK, 0);
                return true;
            }
        }
    }
    if (const auto route = SelectionKey(model_.Get(), key)) {
        bool* held = nullptr;
        if (slash) {
            held = &solo_down_;
        } else if (invert) {
            held = &invert_down_;
        } else if (IsRemovalKey(key.symbol_)) {
            held = &remove_down_;
        }
        if (!held || !std::exchange(*held, true)) {
            view_->Publisher()(route->first, route->second);
        }
        return true;
    }
    if (key.pressed_ && model_.Get().MeshEditing() && model_.Get().menu_ == Menu::NONE) {
        const auto& state    = model_.Get();
        const bool  editable = state.CanEdit() && !state.objects_[state.active_].generator_;
        if (editable && !key.shift_ && key.alt_ && !key.control_ && !key.super_ &&
            key.symbol_ >= '0' && key.symbol_ <= '0' + kMaxPreviewLevel) {
            view_->Publisher()(Command::MESH_LEVEL, key.symbol_ - '0');
            return true;
        }
        if (editable && key.shift_ && !key.alt_ && !key.super_ && !key.control_ &&
            (key.symbol_ == 'e' || key.symbol_ == 'E') && !state.mesh_busy_ &&
            state.selection_ == 2 && !state.parts_.empty() && !mirror_) {
            if (state.handle_tool_ != MeshHandle::EXTRUDE) {
                view_->Publisher()(Command::MESH_HANDLE, static_cast<int>(MeshHandle::EXTRUDE));
            }
            return true;
        }
        if (editable && !key.shift_ && !key.alt_ && !state.mesh_busy_) {
            const bool modified = key.control_ || key.super_;
            auto       tool     = MeshHandle::NONE;
            if (modified && (key.symbol_ == 'r' || key.symbol_ == 'R')) {
                tool = MeshHandle::LOOP_CUT;
            } else if (!state.parts_.empty()) {
                if (modified && state.selection_ != 2 &&
                    (key.symbol_ == 'b' || key.symbol_ == 'B')) {
                    tool = MeshHandle::BEVEL;
                } else if (!modified && state.selection_ == 2) {
                    if (key.symbol_ == 'i' || key.symbol_ == 'I') {
                        tool = MeshHandle::INSET;
                    }
                }
            }
            if (tool != MeshHandle::NONE) {
                if (state.handle_tool_ != tool) {
                    view_->Publisher()(Command::MESH_HANDLE, static_cast<int>(tool));
                }
                return true;
            }
        }
        if (key.alt_ && !key.control_ && !key.super_ && !key.shift_ &&
            (key.symbol_ == 'z' || key.symbol_ == 'Z')) {
            if (!xray_down_) {
                xray_down_ = true;
                view_->Publisher()(Command::MESH_XRAY, 0);
            }
            return true;
        }
        if (mirror_ && (key.symbol_ == 13 || key.symbol_ == 0xff0d || key.symbol_ == 0xff8d)) {
            view_->Publisher()(Command::MESH_ACTION, static_cast<int>(MeshAction::MIRROR));
            return true;
        }
        if (profile_ && (key.symbol_ == 13 || key.symbol_ == 0xff0d || key.symbol_ == 0xff8d)) {
            view_->Publisher()(Command::MESH_ACCEPT, 0);
            return true;
        }
    }
    if (!key.pressed_ || key.control_ || key.alt_ || key.super_) {
        return false;
    }
    if (!key.shift_ && model_.Get().MeshEditing() && model_.Get().menu_ == Menu::NONE &&
        key.symbol_ >= '1' && key.symbol_ <= '3') {
        view_->Publisher()(
            std::array{Command::VERTEX, Command::EDGE, Command::FACE}[key.symbol_ - '1'], 0);
        return true;
    }
    if (!key.shift_ && model_.Get().page_ == Page::INSPECT && model_.Get().menu_ == Menu::NONE &&
        key.symbol_ >= '1' && key.symbol_ <= '4') {
        view_->Publisher()(Command::DIAGNOSE, key.symbol_ - '1');
        return true;
    }
    if (!key.shift_ && (key.symbol_ == 'o' || key.symbol_ == 'O') && CanOrbit(model_.Get().page_) &&
        model_.Get().menu_ == Menu::NONE) {
        view_->Publisher()(Command::ORBIT, 0);
        return true;
    }
    if (key.symbol_ == 'F' || key.symbol_ == 'f') {
        if (model_.Get().mode_ == Mode::SCULPT) {
            if (!stroke_ || (waiting_strokes_.empty() ? stroke_ : waiting_strokes_.back())->Closed()) {
                view_->BeginAdjust(key.shift_, BrushState());
            }
            return true;
        }
        if (!key.shift_ && model_.Get().page_ == Page::INSPECT) {
            view_->Publisher()(Command::ADVANCED, 0);
            return true;
        }
        if (key.shift_ && (model_.Get().ObjectViewport() || model_.Get().MeshEditing())) {
            view_->Publisher()(Command::VIEW_FRAME, 1);
            return true;
        }
        return false;
    }
    if (key.symbol_ == 0xff1b || key.symbol_ == 27) {
        if ((model_.Get().converting_solid_ || model_.Get().object_remesh_ ||
             model_.Get().RepairActive() ||
             PreviewPeek::Available(model_.Get())) &&
            model_.Get().menu_ == Menu::NONE) {
            view_->Publisher()(Command::BACK, 0);
            return true;
        }
        if (model_.Get().LightWorkspace() && model_.Get().menu_ == Menu::NONE) {
            if (const auto bus = events_.lock()) {
                bool handled = false;
                bus->Publish(CancelLightGesture{handled});
                if (handled) {
                    return true;
                }
            }
        }
        /*
         * Abort the captured edit before leaving its tool. Rebinding the viewport
         * cancels the native handle and drops any late worker result.
         */
        if (mirror_ && model_.Get().menu_ == Menu::NONE) {
            view_->Publisher()(Command::OPERATOR, 0);
            return true;
        }
        if (profile_ && model_.Get().menu_ == Menu::NONE) {
            view_->Publisher()(Command::MESH_HANDLE, 0);
            return true;
        }
        if (part_active_ && !part_commit_ && model_.Get().menu_ == Menu::NONE) {
            CancelParts();
            view_->Update(model_.Get());
            return true;
        }
        if (model_.Get().handle_tool_ != MeshHandle::NONE && model_.Get().menu_ == Menu::NONE) {
            view_->Publisher()(Command::MESH_HANDLE, 0);
            return true;
        }
        const auto& state = model_.Get();
        if (state.menu_ == Menu::NONE && state.tool_ != ViewportTool::SELECT &&
            RailEnabled(state, ViewportTool::SELECT)) {
            view_->Publisher()(Command::TOOL, static_cast<int>(ViewportTool::SELECT));
            return true;
        }
        view_->Publisher()(model_.Get().menu_ != Menu::NONE ? Command::DISMISS : Command::BACK, 0);
        return true;
    }
    return false;
}

AioController::~AioController() {
    surface_worker_.request_stop();
    rig_tick_.Cancel();
    rig_lifetime_.reset();
    text_delay_.Cancel();
    text_request_.reset();
    subscriptions_.clear();
    mirror_worker_.request_stop();
    status_ticket_.Cancel();
    preparation_worker_.request_stop();
    backup_ticket_.Cancel();
    if (backup_worker_.joinable()) {
        backup_worker_.join();
    }
    remesh_stop_.request_stop();
    mesh_worker_.request_stop();
    edit_source_.reset();
    ++mesh_ticket_;
    loader_.request_stop();
    mesh_busy_ticket_.Cancel();
    scan_ticket_.Cancel();
    events_.reset();
    view_.reset();
    trace_cache_.reset();
    history_.Clear();
}

/**
 * @brief Dispatch native actions or recompose from the updated snapshot.
 * @param command User intent.
 * @param value Selection or numeric adjustment.
 */
void AioController::Handle(Command command, int value) {
    if (model_.Get().converting_solid_) {
        switch (command) {
        case Command::CANCEL_SOLID_MESH:
        case Command::DOCUMENT_HISTORY:
        case Command::BACK: ConvertSolid(true); return;
        case Command::CLOSE: static_cast<void>(host_->GetWindow()->RequestClose()); return;
        case Command::PROJECTION:
        case Command::ORBIT: break;
        default: return;
        }
    } else if (command == Command::SOLID_TO_MESH) {
        ConvertSolid(false);
        return;
    } else if (command == Command::CANCEL_SOLID_MESH) {
        return;
    }
    if (command >= Command::REMESH_METHOD && command <= Command::REMESH_WIRE) {
        RemeshAction(command, value);
        return;
    }
    if (model_.Get().object_remesh_ && model_.Get().mesh_error_ &&
        command != Command::BACK && command != Command::AUDIT_CANCEL) {
        // A failed job owns no geometry. Release its error message before the next action.
        Review(Command::AUDIT_CANCEL);
    }
    if (model_.Get().object_remesh_) {
        switch (command) {
        case Command::BACK:
        case Command::AUDIT_CANCEL:
        case Command::DOCUMENT_HISTORY:
            Review(Command::AUDIT_CANCEL);
            return;
        case Command::AUDIT_APPLY:
            Review(command);
            return;
        case Command::CLOSE:
            static_cast<void>(host_->GetWindow()->RequestClose());
            return;
        case Command::ZOOM:
            static_cast<void>(
                host_->GetWindow()->PerformFrameAction(UI::WindowFrameAction::TOGGLE_MAXIMIZE));
            return;
        case Command::MINIMIZE:
            static_cast<void>(host_->GetWindow()->Minimize());
            return;
        case Command::ORBIT:
        case Command::PROJECTION:
        case Command::VIEW_FRAME:
        case Command::VIEW_AXIS:
        case Command::VIEW_DIRECTION:
        case Command::VIEW_HISTORY:
            break;
        default:
            return;
        }
    }
    if (command == Command::BRUSH_LIBRARY) {
        if (!stroke_ || (waiting_strokes_.empty() ? stroke_ : waiting_strokes_.back())->Closed())
            view_->BrowseBrushes(BrushState());
        return;
    }
    if (command == Command::IMAGE && (!model_.Get().ViewportReady() || !model_.Get().CanExport())) {
        return;
    }
    /*
     * Appearance is window chrome. Keep repair candidates and live document work intact.
     */
    if (command == Command::THEME_MENU || command == Command::THEME ||
        (command == Command::DISMISS && model_.Get().menu_ == Menu::THEME)) {
        model_.Apply(command, value);
        if (command == Command::THEME && value >= 0 &&
            static_cast<std::size_t>(value) < kThemeNames.size()) {
            if (const auto bus = events_.lock()) {
                bus->Publish(ThemeRequest{static_cast<ThemeMode>(value)});
            }
        }
        view_->Update(model_.Get());
        return;
    }
    if (command == Command::EXPORT && !model_.Get().CanExport()) {
        return;
    }
    if (command == Command::FONT_SELECTED) {
        font_index_ = value;
        return;
    }
    /*
     * Do not replace the host on a document or menu transition.
     */
    if (model_.Get().project_busy_) {
        return;
    }
    if (mirror_ && HandleMirror(command, value)) {
        return;
    }
    if (command >= Command::SURFACE_FILTER && command <= Command::SURFACE_BOOL_MOTION) {
        SurfaceAction(command, value);
        return;
    }
    if (model_.Get().SurfaceEditing()) {
        if (command == Command::PROJECTION) {
            auto next = model_.Get();
            next.surface_.view_.perspective_ = value != 0;
            model_.Restore(std::move(next));
            view_->Update(model_.Get());
            return;
        }
        if ((command >= Command::MESH_ACTION && command <= Command::MESH_XRAY) ||
            command == Command::VERTEX || command == Command::EDGE || command == Command::FACE ||
            command == Command::OPERATOR || command == Command::CONVERT_MESH) return;
        if (command == Command::DOCUMENT_HISTORY &&
            model_.Get().surface_.Active()) {
            if (model_.Get().surface_.PointStroke()) {
                SurfaceAction(Command::SURFACE_UNPOINT, value);
            } else {
                SurfaceAction(Command::SURFACE_CANCEL, 0);
            }
            return;
        }
    }
    if (command >= Command::RIG_OPEN && command <= Command::RIG_MOVE_KEY) {
        RigAction(command, value);
        return;
    }
    if (model_.Get().rig_) {
        switch (command) {
        case Command::BACK: RigAction(Command::RIG_ACTION, int(RigOp::CANCEL)); return;
        case Command::DOCUMENT_HISTORY: SubmitRig({value ? RigOp::REDO : RigOp::UNDO}); return;
        case Command::VIEW_FRAME:
        case Command::VIEW_AXIS:
        case Command::VIEW_DIRECTION:
        case Command::VIEW_HISTORY:
        case Command::ORBIT:
            return;
        case Command::PROJECTION:
            model_.Apply(command, value);
            view_->Update(model_.Get());
            return;
        case Command::CLOSE:
        case Command::MINIMIZE:
        case Command::ZOOM: break;
        default: return;
        }
    }
    if (command == Command::REPAIR_OPEN) {
        const auto& source = model_.Get();
        if (!source.ObjectReady() || !source.CanEdit() || source.HasSurface()) {
            return;
        }
        if (source.report_) {
            model_.Apply(command, value);
            view_->Update(model_.Get());
        } else {
            Review(Command::INSPECT);
        }
        return;
    }
    if (model_.Get().RepairActive()) {
        const auto& task = model_.Get();

        /*
         * Block selection and document edits from background shortcuts while the report
         * belongs to this one object. Orbit, projection and framing stay live.
         */
        switch (command) {
        case Command::REPAIR_EXIT: Review(command); return;
        case Command::BACK:
            Review(task.preview_ || task.auditing_ ? Command::AUDIT_CANCEL : Command::REPAIR_EXIT);
            return;
        case Command::PATCH:
            if (task.preview_ && task.report_ && task.report_->difference_) {
                model_.Apply(command, value);
                view_->Update(model_.Get());
            }
            return;
        case Command::REPAIR_SCOPE:
        case Command::REPAIR_LIMIT:
            if (task.ObjectReady() && task.report_ && task.report_->CanPatch() && !task.preview_ &&
                !task.auditing_) {
                model_.Apply(command, value);
                view_->Update(model_.Get());
            }
            return;
        case Command::REPAIR_KEEP_SOURCE:
        case Command::REPAIR_PREVIEW: Review(command); return;
        case Command::AUDIT_CANCEL:
        case Command::AUDIT_COMPARE:
        case Command::AUDIT_APPLY:
        case Command::AUDIT_FOCUS:
        case Command::AUDIT_STEP:
        case Command::REVIEW_VOXEL:
        case Command::INSPECT:
        case Command::VIEW_FRAME:
        case Command::VIEW_AXIS:
        case Command::VIEW_DIRECTION:
        case Command::VIEW_HISTORY:
        case Command::DOCUMENT_HISTORY:
        case Command::PROJECTION:
        case Command::ORBIT:
        case Command::OUTLINE:
        case Command::MODE:
        case Command::CLOSE:
        case Command::MINIMIZE:
        case Command::ZOOM:
        case Command::EXPORT:
        case Command::PROJECT_SAVE:
        case Command::PROJECT_SAVE_AS:
        case Command::LANGUAGE_MENU:
        case Command::LANGUAGE:
        case Command::DISMISS: break;
        default: return;
        }
    }
    if (command == Command::PHYSICS_PREVIEW) return view_->Transport().TogglePreview();
    if (command == Command::PHYSICS_BAKE) return view_->Transport().ToggleBake();
    if (command == Command::PHYSICS_DROP) return view_->Transport().TryDrop();
    if (command == Command::PHYSICS_RESTORE) return view_->Transport().RestorePreview();
    if (stroke_) {
        const auto& latest = waiting_strokes_.empty() ? stroke_ : waiting_strokes_.back();
        if (latest->AfterRelease(command, value)) {
            if (command != Command::DOCUMENT_HISTORY) {
                /*
                 * A slider can send several values before the worker finishes.
                 * Project only the new action until a new mesh becomes current.
                 */
                if (!brush_draft_) {
                    brush_draft_ = std::make_unique<AioModel>(model_);
                }
                brush_draft_->Apply(command, value);
                view_->Update(BrushState());
            }
        } else if (
            command == Command::DOCUMENT_HISTORY || command == Command::BACK ||
            command == Command::REMESH) {
            SculptPointer({SculptInput::Phase::CANCEL});
        }
        return;
    }
    if (command == Command::AUDIT_FOCUS || command == Command::AUDIT_STEP) {
        const auto row   = model_.Get().finding_row_;
        const auto index = model_.Get().finding_index_;
        model_.Apply(command, value);
        const auto& current = model_.Get();
        if (row != current.finding_row_) {
            view_->Update(current);
        } else if (index != current.finding_index_) {
            view_->StepFinding(current);
        }
        return;
    }
    if (command == Command::TRANSFORM_RESET) {
        using Target      = TransformReset::Target;
        const auto& state = model_.Get();
        if (state.ObjectReady() && !state.selected_objects_.empty() && value >= 0 &&
            value <= static_cast<int>(Target::ALL)) {
            if (const auto bus = events_.lock()) {
                bus->Publish(TransformReset{static_cast<Target>(value)});
            }
        }
        return;
    }
    if (text_request_ &&
        (command == Command::PROJECT_SAVE || command == Command::PROJECT_SAVE_AS ||
         command == Command::EXPORT || (command == Command::ADD_TEXT && !adding_text_))) {
        after_text_ = command;
        return;
    }
    if (command == Command::ADD_TEXT || command == Command::TEXT_PICK ||
        command == Command::TEXT_EDIT || command == Command::TEXT_PROFILE ||
        command == Command::TEXT_FACE) {
        TextAction(command, value);
        return;
    }
    if (command == Command::FINISH_SPLIT && value < 0) {
        if (auto bus = events_.lock(); bus && model_.Get().finish_split_) {
            bus->Publish(FinishSplit{-std::clamp(value, -950, -50)});
        }
        return;
    }
    if (command == Command::IBL_PRESET) {
        LoadPanorama({}, value);
        return;
    }
    if (command == Command::IBL_LOAD) {
        ChoosePanorama();
        return;
    }
    if (command == Command::FINISH_LOAD) {
        ChooseFinishMap();
        return;
    }
    if (command == Command::FINISH_PREVIEW || command == Command::FINISH_HOVER ||
        (command == Command::COLOR_PREVIEW && model_.Get().menu_ == Menu::FINISH_TINT)) {
        const auto& state = model_.Get();
        if (const auto bus = events_.lock(); bus && state.CanFinish()) {
            auto finish = state.Surface();
            if (command == Command::COLOR_PREVIEW) {
                finish.Set(state.tint_channel_, value);
                finish.StartEmission(state.tint_channel_);
            }
            if (command == Command::FINISH_HOVER && value >= 0 && value < 4) {
                finish = state.PresetCandidate(value);
            }
            if (command == Command::FINISH_PREVIEW) {
                ApplyFinishEdit(finish, value);
            }
            bus->Publish(FinishPreview{state.active_, std::move(finish)});
        }
        return;
    }
    if (const auto& current = model_.Get();
        current.CanFinish() &&
        (current.menu_ == Menu::FINISH_LIST || current.menu_ == Menu::FINISH_TINT)) {
        if (const auto bus = events_.lock()) {
            bus->Publish(FinishPreview{current.active_, current.Surface()});
        }
    }
    if (command == Command::COLOR_PREVIEW) {
        const auto& state = model_.Get();
        LightPreview preview{state.lighting_};
        int* field = nullptr;
        if (state.menu_ == Menu::LAMP_TINT && state.LampSelected()) {
            field = &preview.lighting_.lamps_[state.active_light_].color_;
        } else if (state.menu_ == Menu::AMBIENT_TINT) {
            field = &preview.lighting_.ambient_;
        }
        if (const auto bus = events_.lock(); bus && field) {
            preview.lighting_.enabled_ |= *field != value;
            *field = std::clamp(value,0,0xffffff);
            bus->Publish(preview);
        }
        return;
    }
    if (command == Command::MATCAP_PREVIEW) {
        if (const auto bus = events_.lock(); bus && (model_.Get().mode_ == Mode::SCULPT || model_.Get().SurfaceEditing())) {
            bus->Publish(MatcapPreview{value});
        }
        return;
    }
    if (command == Command::MESH_ACCEPT) {
        AcceptProfile();
        return;
    }
    if (command == Command::MESH_SEGMENTS && model_.Get().handle_tool_ == MeshHandle::LOOP_CUT &&
        !model_.Get().mesh_busy_) {
        /*
         * The strip count is a draft until the cut commits. Preserve the captured
         * gesture and its seed across wheel ticks instead of rebuilding the workspace.
         */
        const auto previous = model_.Get().bevel_segments_;
        model_.Apply(command, value);
        const auto count = model_.Get().bevel_segments_;
        if (count != previous) {
            view_->HandleValue(0, count);
            if (const auto bus = events_.lock()) {
                bus->Publish(CutPreview{count, std::nullopt});
            }
        }
        return;
    }
    if (command == Command::MESH_SEGMENTS && profile_) {
        const auto count = std::clamp(profile_segments_ + value, 1, 16);
        if (count == profile_segments_) {
            return;
        }
        profile_segments_ = count;
        view_->HandleValue(*profile_->amount_, profile_segments_, true);
        DragParts(*profile_);
        return;
    }
    /*
     * A released bevel belongs to its source selection until an explicit
     * decision. Browsing a toolbar page or a menu must not discard that work.
     */
    const bool domain =
        command == Command::VERTEX || command == Command::EDGE || command == Command::FACE;
    if (profile_ && command != Command::DOCUMENT_HISTORY) {
        if (command == Command::MESH_HANDLE && value == 0) {
            CancelParts();
        } else {
            const bool browse = command == Command::MODE_MENU || command == Command::DISMISS ||
                                (command == Command::OPERATOR && value >= 0);
            if (browse || model_.Get().menu_ != Menu::NONE) {
                model_.Apply(browse ? command : Command::DISMISS, value);
                view_->Update(model_.Get());
            }
            if (!browse && (domain || command == Command::MODE || command == Command::TOOL ||
                            command == Command::MESH_HANDLE || command == Command::OPERATOR ||
                            command == Command::MESH_ACTION)) {
                view_->PromptProfile();
            }
            return;
        }
    } else if (part_active_ && !part_commit_ && command == Command::MESH_HANDLE) {
        CancelParts();
    }
    if (part_active_ && command == Command::DOCUMENT_HISTORY) {
        CancelParts();
        view_->Update(model_.Get());
        return;
    }
    /*
     * The worker returns ids in the domain it started with. Keep only the last
     * intent, including a return to the original domain before completion.
     */
    if (domain && edit_source_ && model_.Get().mode_ == Mode::EDIT && model_.Get().mesh_busy_) {
        pending_domain_ = command;
        return;
    }
    if (part_active_) {
        return;
    }
    // Header language actions must not dismiss the repair draft or interrupt its worker.
    const bool repairLanguage = model_.Get().RepairActive() &&
                                (command == Command::LANGUAGE_MENU ||
                                 command == Command::LANGUAGE || command == Command::DISMISS);
    if (!repairLanguage &&
        (model_.Get().preview_ || model_.Get().auditing_ ||
         (model_.Get().mesh_busy_ && model_.Get().remesh_)) &&
        command != Command::PROJECTION && command != Command::ORBIT) {
        if (command == Command::AUDIT_APPLY || command == Command::AUDIT_COMPARE) {
            Review(command);
        } else if (
            command == Command::AUDIT_CANCEL || command == Command::BACK ||
            command == Command::DOCUMENT_HISTORY || command == Command::REMESH) {
            Review(Command::AUDIT_CANCEL);
        } else if (command == Command::CLOSE) {
            static_cast<void>(host_->GetWindow()->RequestClose());
        }
        return;
    }
    if (model_.Get().mesh_busy_ && command == Command::DOCUMENT_HISTORY) {
        mesh_worker_.request_stop();
        ++mesh_ticket_;
        edit_source_.reset();
        pending_domain_.reset();
        auto state       = model_.Get();
        state.mesh_busy_ = false;
        if (state.channel_busy_) {
            sculpt_cache_ = std::make_shared<SculptCache>();
        }
        state.channel_busy_ = false;
        state.menu_         = Menu::NONE;
        model_.Restore(std::move(state));
        view_->Update(model_.Get());
        return;
    }
    if (model_.Get().mesh_busy_ && command != Command::PROJECTION && command != Command::ORBIT &&
        command != Command::MESH_CAGE) {
        return;
    }
    if (command == Command::KNIFE_COMMIT || command == Command::KNIFE_BACK) {
        if (model_.Get().MeshEditing() && model_.Get().handle_tool_ == MeshHandle::KNIFE) {
            if (command == Command::KNIFE_COMMIT) {
                CommitKnife();
            } else if (const auto bus = events_.lock()) {
                bus->Publish(KnifeControl{});
            }
        }
        return;
    }
    if (command == Command::OPERATOR && value == -1) {
        static_cast<void>(HandleMirror(command, value));
        return;
    }
    if (domain || command == Command::MESH_HANDLE) {
        if (model_.Get().mode_ == Mode::EDIT && ApplyEditTool(command, value)) {
            view_->Update(model_.Get());
        }
        return;
    }
    if (command == Command::MESH_LEVEL || command == Command::MESH_ACTION) {
        EditMesh(command, value);
        return;
    }
    if (!model_.Get().SampleOnly() && command == Command::PRINT) {
        return;
    }
    switch (command) {
    case Command::ALIGN:
        if (model_.Get().menu_ != Menu::NONE) {
            model_.Apply(Command::DISMISS, 0);
            view_->Update(model_.Get());
        }
        if (const auto bus = events_.lock(); bus && model_.Get().CanRemoveSelection()) {
            bus->Publish(PlaceOnBed{static_cast<PlaceOnBed::Policy>(value)});
        }
        return;
    case Command::SCENE_FOLDER: ManageScene({SceneRequest::Kind::CREATE}); return;
    case Command::SCENE_REVEAL: ManageScene({SceneRequest::Kind::REVEAL}); return;
    case Command::SCENE_REMOVE: ManageScene({SceneRequest::Kind::REMOVE}); return;
    case Command::DELETE_SELECTED:
        if (!model_.Get().scene_extra_.empty() && model_.Get().ObjectReady()) {
            ManageScene({SceneRequest::Kind::REMOVE});
            return;
        }
        if (model_.Get().LampSelected()) {
            command = Command::REMOVE_LIGHT;
            value   = model_.Get().active_light_;
            break;
        }
        DeleteSelection();
        return;
    case Command::SCULPT_LEVEL:
    case Command::SCULPT_CHANNEL:  UpdateSculptSurface(command, value); return;
    case Command::PROJECT_SAVE:
    case Command::PROJECT_SAVE_AS:
    case Command::PROJECT_OPEN:
    case Command::PROJECT_RECOVER: ChooseProject(command); return;
    case Command::INSPECT:
    case Command::DIAGNOSE:
    case Command::AUDIT_REPAIR:
    case Command::AUDIT_CAP:
    case Command::REMESH:          Review(command); return;
    case Command::IMPORT_MODEL:
    case Command::IMPORT_IMAGE:    ChooseImport(command); return;
    case Command::RESET_PRIMITIVE:
    case Command::STEP_PARAMETER:  {
        const auto& state = model_.Get();
        if (state.objects_.empty()) {
            return;
        }
        const auto& item = state.objects_[state.active_];
        const auto  bus  = events_.lock();
        if (!bus || state.mode_ != Mode::OBJECT || state.page_ != Page::OBJECT || !state.Single() ||
            item.locked_ || !item.generator_) {
            return;
        }
        auto next = *item.generator_;
        if (command == Command::RESET_PRIMITIVE) {
            next = DefaultPrimitive(item.kind_, state.primitive_span_);
        } else {
            if (value < -3 || value > 3 || !value) {
                return;
            }
            const int slot = (value < 0 ? -value : value) - 1;
            if (!next.IsCount(slot) ||
                !next.Set(slot, next.values_[slot] + (value < 0 ? -1.f : 1.f))) {
                return;
            }
        }
        if (next == *item.generator_) {
            return;
        }
        auto mesh = MakePrimitive(next);
        if (mesh.geometry_) {
            auto before = state;
            model_.Revise(next, mesh);
            bus->Publish(PrimitiveRebuilt{state.active_, next, std::move(mesh)});
            Remember(std::move(before));
            view_->Update(model_.Get());
        }
        return;
    }
    case Command::SURFACE_NEW: {
        const auto& state = model_.Get();
        if (state.importing_ || state.mode_ != Mode::OBJECT || state.page_ != Page::OBJECT) return;
        auto bus = events_.lock();
        auto version = NewSurface();
        if (!bus || !version) return;
        ModelImport part;
        part.exact_ = version;
        part.geometry_ = version->display_;
        part.extents_ = version->size_;
        part.vertices_ = version->cage_->points_.size();
        part.triangles_ = version->cage_->corners_.size()/3;
        part.name_ = Translate("@cadBody");
        part.filename_ = part.name_ + ".step";
        const bool hasScene = !state.objects_.empty();
        if (!bus->Publish(part) || !model_.Get().HasSurface()) return;
        Handle(Command::MODE, int(Mode::EDIT));
        if (hasScene && model_.Get().SurfaceEditing()) {
            // Enter the new part at a useful scale without changing scene visibility.
            auto editing = model_.Get();
            editing.surface_.isolate_ = true;
            model_.Restore(std::move(editing));
            view_->Update(model_.Get());
        }
        if (model_.Get().SurfaceEditing()) {
            bus->Publish(FrameView{.first_mesh_ = true, .margin_ = 1.24f});
        }
        return;
    }
    case Command::ADD: {
        const auto& state = model_.Get();
        if (state.importing_ || state.mode_ != Mode::OBJECT || state.page_ != Page::OBJECT) {
            return;
        }
        const auto mesh = MakePrimitive(DefaultPrimitive(value, state.primitive_span_));
        const auto bus  = events_.lock();
        if (!mesh.geometry_ || !bus || !bus->Publish(PrimitiveAdded{mesh})) {
            return;
        }
        auto       before = model_.Get();
        const bool first  = before.objects_.empty();
        model_.Append(value, mesh);
        Remember(std::move(before), mesh);
        view_->Update(model_.Get());
        if (first) {
            bus->Publish(FrameView{.first_mesh_ = true});
        }
        return;
    }
    /*
     * The navigation subscriber handles these without replacing the workspace.
     */
    case Command::VIEW_AXIS:
    case Command::VIEW_DIRECTION:
    case Command::VIEW_FRAME:
    case Command::VIEW_HISTORY:
    case Command::ORBIT:            return;
    case Command::DOCUMENT_HISTORY: Replay(value != 0); return;
    case Command::CLOSE:            static_cast<void>(host_->GetWindow()->RequestClose()); return;
    case Command::MINIMIZE:         static_cast<void>(host_->GetWindow()->Minimize()); return;
    case Command::ZOOM:
        static_cast<void>(
            host_->GetWindow()->PerformFrameAction(UI::WindowFrameAction::TOGGLE_MAXIMIZE));
        return;
    case Command::LANGUAGE: {
        const auto previous = std::string(UI::LocalizationManager::GetInstance().GetLocale());
        const auto next     = std::string(kLanguages.at(value).locale_);
        if (previous != next) {
            if (!SetLanguage(next)) {
                return;
            }
            Record(LanguageItem{previous, next});
            if (const auto bus = events_.lock()) {
                bus->Publish(LocaleChanged{});
            }
        }
        break;
    }
    default: break;
    }
    auto before = model_.Get();
    model_.Apply(command, value);
    if (command == Command::ADD_LIGHT &&
        model_.Get().lighting_.lamps_.size() > before.lighting_.lamps_.size()) {
        auto state = model_.Get();
        auto& lamp = state.lighting_.lamps_.back();
        if (const auto bus = events_.lock()) {
            bus->Publish(LightFrame{
                before.selected_objects_.empty(),
                [&lamp](auto target, float distance) {
                    lamp.target_   = target;
                    lamp.distance_ = distance;
                    if (lamp.kind_ == Lamp::AREA) {
                        // Keep the emitting plane clear of the mesh at the initial camera fit.
                        lamp.distance_ = std::max(.01f, distance * .8f);
                        lamp.width_    = std::clamp(int(lamp.distance_ * .50f), 1, 5000);
                        lamp.height_   = std::clamp(int(lamp.distance_ * .32f), 1, 5000);
                    }
                }});
        }
        model_.Restore(std::move(state));
    }
    const bool enterSculpt = before.mode_ != Mode::SCULPT && model_.Get().mode_ == Mode::SCULPT;
    if (command != Command::FINISH_PASS && command != Command::SKIP_SCAN &&
        command != Command::PHYSICS_PIN) {
        Remember(std::move(before));
    }
    view_->Update(model_.Get());
    if (enterSculpt) {
        if (command == Command::REVIEW_VOXEL) {
            view_->RevealVoxelSettings();
        }
        PrepareSculpt();
    }
    SchedulePass();
    /*
     * Child windows inherit the main GPU backend and block input to the owner.
     */
    if (IsDialog(command)) {
        const auto& state   = model_.Get();
        auto        options = options_;
        options.owner_      = host_->GetWindow();
        ImageExportModel image;
        if (command == Command::IMAGE) {
            if (!state.ViewportReady() || !state.CanExport()) {
                return;
            }
            // An object-mode snapshot uses the live raster viewport, including after
            // returning from a tab that last rendered with a path tracer.
            image.document_ = events_;
            image.tier_ = state.mode_ == Mode::RENDER ? state.tier_ : RenderTier::NORMAL;
            image.full_hd_ = state.mode_ == Mode::RENDER && state.resolution_ != 0;
            if (image.tier_ == RenderTier::TRACE) {
                // Keep the main editor available until the user asks to save the finished frame.
                TraceOutput output;
                if (const auto bus = events_.lock()) {
                    bus->Publish(output);
                }
                if (!output.image_) {
                    return;
                }
                image.samples_ = state.samples_;
                image.completed_ = state.samples_;
                image.image_ = std::move(output.image_);
                image.device_ = output.denoised_ ? "GPU  ·  OIDN" : "GPU";
                image.ready_ = true;
                image.status_ = state.denoise_ && !output.denoised_ ? "@renderRaw" : "@renderDone";
            }
        }
        OpenDialog(*app_, options, command, view_->Publisher(),
                   command == Command::EXPORT ? Snapshot(state.RepairActive(), true) : Project{},
                   font_index_, std::move(image), DocumentTitle(), events_.lock());
    }
}

/**
 * @brief Dismiss the menu before entering the system's modal event loop.
 * @param command Import a polygon file or a standalone reference image.
 */
void AioController::ChooseImport(Command command) {
    if (model_.Get().importing_ || model_.Get().mesh_busy_) {
        return;
    }
    model_.Apply(Command::DISMISS, 0);
    view_->Update(model_.Get());
    const bool            image = command == Command::IMPORT_IMAGE;
    FileSelector::Options options;
    options.title_ = Translate(image ? "@referenceImage" : "@importMesh");
    if (image) {
        options.extensions_ = {"jpg", "jpeg", "png"};
    } else {
        options.extensions_.assign(kModelExtensions.begin(), kModelExtensions.end());
    }
    const auto weak = std::weak_ptr<AioView>(view_);
    auto       file = FileSelector::SelectFile(options);
    if (weak.expired() || !host_ || host_->GetWindow()->IsClosed()) {
        return;
    }
    if (file) {
        LoadFile(std::move(file).GetValue(), image);
    } else if (file.GetError() != std::errc::operation_canceled) {
        auto state         = model_.Get();
        state.file_status_ = image ? "@imageError" : "@modelFailed";
        model_.Restore(std::move(state));
        view_->Update(model_.Get());
    }
}

/**
 * @brief Decode and triangulate immutable mesh buffers away from the UI.
 * @param path Local file confirmed in the picker.
 * @param image Use the reference plane importer instead of the polygon loader.
 */
void AioController::LoadFile(std::filesystem::path path, bool image) {
    if (model_.Get().importing_) {
        return;
    }
    model_.BeginImport();
    view_->Update(model_.Get());
    loader_ = std::jthread([weak = events_, image, path = std::move(path)](std::stop_token stop) {
        const auto result = image ? LoadReference(path) : LoadModel(path);
        /*
         * A full UI queue must not leave the import button permanently busy.
         * Only retry while the owning window can still consume the message.
         */
        while (!stop.stop_requested()) {
            const auto events = weak.lock();
            if (!events || events->TryPost(result)) {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
        }
    });
}

/**
 * @brief Drive the offline demonstration with one cancellable UI task at a time.
 */
void AioController::SchedulePass() {
    scan_ticket_.Cancel();
    const auto& state = model_.Get();
    if (state.page_ != Page::SCAN || state.menu_ != Menu::NONE) {
        return;
    }

    /*
     * Production inspections can deliver FINISH_PASS from the geometry service.
     * A full queue must never strand a user on the simulation screen.
     */
    const auto due =
        Common::Deadline::Clock::now() + std::chrono::milliseconds(ScanDuration(state));
    scan_ticket_ = app_->GetTaskRunner().TryPostCancelableAt(
        Common::TaskQueue::Task([this, weak = std::weak_ptr<AioView>(view_)] {
            if (weak.lock() && app_ && host_ && !host_->GetWindow()->IsClosed()) {
                view_->Publisher()(Command::FINISH_PASS, 0);
            }
        }),
        due);
    if (!scan_ticket_) {
        view_->Publisher()(Command::SKIP_SCAN, 0);
    }
}

}
