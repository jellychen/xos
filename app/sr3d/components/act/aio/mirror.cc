/**
 * @file mirror.cc
 * @brief Preview a local bisect, reflection and subdivision before one explicit Apply.
 */
#include "c.h"
#include "app/sr3d/event/window.h"
#include "app/sr3d/model/mirror.h"
#include <tuple>

namespace XOS::Sr3d::Detail {
namespace {
using Phase = TransformChanged::Phase;

/**
 * @brief Render the evaluated surface, but edit only the original control points.
 * @param frame Complete reflection of the current source.
 * @return Display-only version with the source's picking and overlay index space.
 */
std::shared_ptr<const MeshVersion> EditableMirror(const MirrorFrame& frame) {
    if (!frame.result_.version_) {
        return {};
    }
    auto display   = std::make_shared<MeshVersion>(*frame.result_.version_);
    display->cage_ = frame.source_;
    display->control_.reset();
    return display;
}
}

/**
 * @brief Keep mirror settings and source edits isolated from the saved mesh.
 * @param command Window action before normal command routing.
 * @param value Source direction, offset, axis or requested subdivision level.
 * @return True if the mirror transaction consumed the intent.
 */
bool AioController::HandleMirror(Command command, int value) {
    const auto& state = model_.Get();
    if (!mirror_) {
        if (!state.MeshEditing() || !state.CanEdit() || state.mesh_busy_ ||
            state.objects_[state.active_].generator_) {
            return true;
        }
        std::shared_ptr<const Cage> cage;
        if (const auto bus = events_.lock()) {
            bus->Publish(ReadCage{state.active_, [&cage](auto source) { cage = std::move(source); }});
        }
        if (!cage || cage->channels_) {
            auto next        = state;
            next.mesh_error_ = true;
            model_.Restore(std::move(next));
            view_->Update(model_.Get());
            return true;
        }
        mirror_.emplace(MirrorDraft{state, std::move(cage)});
        auto        next    = state;
        const auto& version = state.objects_[state.active_].version_;
        next.mirror_level_  = version ? version->level_ : 0;
        next.handle_tool_   = MeshHandle::NONE;
        next.menu_          = Menu::NONE;
        next.operation_     = -1;
        model_.Restore(std::move(next));
        RequestMirror();
        return true;
    }
    if (command == Command::BACK || command == Command::OPERATOR ||
        command == Command::DOCUMENT_HISTORY) {
        FinishMirror(false);
        return true;
    }
    if (command == Command::VIEW_AXIS || command == Command::VIEW_FRAME ||
        command == Command::VIEW_DIRECTION || command == Command::PROJECTION ||
        command == Command::ORBIT || command == Command::DISMISS || command == Command::CLOSE) {
        return false;
    }
    if (mirror_->releasing_ && command == Command::MESH_ACTION &&
        value == static_cast<int>(MeshAction::MIRROR)) {
        mirror_->applying_ = true;
        return true;
    }
    if (mirror_->dragging_ || mirror_->applying_) {
        return true;
    }
    switch (command) {
    case Command::MESH_AXIS:
    case Command::MESH_SIDE:
    case Command::MESH_TOLERANCE: {
        const auto old = std::tuple(state.axis_, state.positive_, state.tolerance_);
        model_.Apply(command, value);
        if (old != std::tuple(state.axis_, state.positive_, state.tolerance_)) {
            RequestMirror();
        }
        return true;
    }
    case Command::MESH_LEVEL: {
        if (value == state.mirror_level_ || value < 0 || value > kMaxPreviewLevel ||
            !FitsSubdivision(mirror_->source_->corners_.size(), value)) {
            return true;
        }
        auto next          = state;
        next.mirror_level_ = value;
        model_.Restore(std::move(next));
        RequestMirror();
        return true;
    }
    case Command::MESH_ACTION:
        if (value == static_cast<int>(MeshAction::MIRROR) && !state.mesh_error_) {
            mirror_->applying_ = true;
            if (!state.mirror_pending_) {
                FinishMirror(true);
            }
        }
        return true;
    case Command::VERTEX:
    case Command::EDGE:
    case Command::FACE:
        ApplyEditTool(command, value, mirror_->source_);
        view_->Update(model_.Get());
        return true;
    case Command::MODE_MENU:
    case Command::TOOL:
    case Command::MESH_CAGE:
    case Command::MESH_ISOLATE:
    case Command::MESH_XRAY:
    case Command::MESH_CLEAR: return false;
    default:
        if (state.menu_ != Menu::NONE) {
            model_.Apply(Command::DISMISS, 0);
            view_->Update(model_.Get());
        }
        return true;
    }
}

/**
 * @brief Submit an absolute change. Only the most recent waiting input needs evaluation.
 * @param drag Optional deformation in the immutable source's local coordinates.
 */
void AioController::RequestMirror(std::optional<PartDrag> drag) {
    auto state = model_.Get();
    if (drag && drag->phase_ == Phase::CANCEL) {
        if (mirror_->dragging_) {
            mirror_->dragging_ = false;
            ++mirror_sequence_;
            mirror_next_.reset();
            if (const auto bus = events_.lock()) {
                bus->Publish(PartPreview{});
            }
            RequestMirror();
        }
        return;
    }
    if (drag && (!drag->vertices_ || drag->source_ != mirror_->source_)) {
        return;
    }
    MirrorFrame frame;
    frame.sequence_ = ++mirror_sequence_;
    frame.source_   = mirror_->source_;
    frame.request_  = {
        .action_    = MeshAction::MIRROR,
        .domain_    = state.selection_,
        .axis_      = state.axis_,
        .positive_  = state.positive_,
        .tolerance_ = MirrorDistance(state.tolerance_),
        .level_     = state.mirror_level_,
        .selected_  = state.parts_};
    mirror_->dragging_  = drag.has_value();
    mirror_->releasing_ = drag && drag->phase_ == Phase::COMMIT;
    frame.drag_        = std::move(drag);
    mirror_next_       = std::move(frame);
    mirror_->ready_.reset();
    if (!mirror_->dragging_) {
        mirror_->stop_.request_stop();
        state.mirror_pending_ = true;
        state.mesh_error_     = false;
        model_.Restore(std::move(state));
        view_->Update(model_.Get());
    }
    StartMirror();
}

/** @brief Evaluate at most one surface at a time without blocking the window. */
void AioController::StartMirror() {
    if (mirror_running_ || !mirror_next_) {
        return;
    }
    mirror_running_ = true;
    mirror_->stop_  = std::stop_source();
    auto frame      = std::move(*mirror_next_);
    mirror_next_.reset();
    mirror_worker_ = std::jthread([weak = events_, frame = std::move(frame),
                                   source = mirror_->stop_](std::stop_token stop) mutable {
        std::stop_callback shutdown(stop, [source]() mutable { source.request_stop(); });
        try {
            if (frame.drag_) {
                const auto& drag = *frame.drag_;
                frame.source_    = MirrorTransform(
                    *drag.source_, *drag.vertices_, drag.delta_, frame.request_);
            }
            auto ids = std::make_shared<PartIds>();
            frame.result_.version_ =
                EvaluateMesh(frame.source_, frame.request_, source.get_token(), ids.get());
            if (frame.result_.version_) {
                frame.result_.selection_ = std::move(ids);
            }
        } catch (const std::exception&) {
            frame.result_ = {};
        }
        while (!stop.stop_requested()) {
            const auto bus = weak.lock();
            if (!bus || bus->TryPost(frame)) {
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
    });
}

/**
 * @brief Publish intermediate drag frames while dropping superseded parameter changes.
 * @param frame Window-local worker result.
 */
void AioController::ReceiveMirror(const MirrorFrame& frame) {
    mirror_running_ = false;
    if (!mirror_ || frame.sequence_ != mirror_sequence_) {
        if (mirror_next_ && mirror_next_->drag_ && frame.drag_ &&
            frame.drag_->phase_ == Phase::PREVIEW &&
            frame.drag_->source_ == mirror_next_->drag_->source_ && frame.result_.version_) {
            if (const auto bus = events_.lock()) {
                bus->Publish(PartPreview{EditableMirror(frame)});
            }
        }
        StartMirror();
        return;
    }
    if (frame.drag_ && frame.drag_->phase_ == Phase::PREVIEW) {
        if (const auto bus = events_.lock()) {
            bus->Publish(PartPreview{EditableMirror(frame)});
        }
        return;
    }
    mirror_->dragging_    = false;
    mirror_->releasing_   = false;
    auto state            = model_.Get();
    state.mirror_pending_ = false;
    state.mesh_error_     = !frame.result_.version_;
    if (frame.result_.version_) {
        mirror_->source_   = frame.source_;
        mirror_->ready_    = frame;
        state.mirror_view_ = EditableMirror(frame);
    } else {
        mirror_->applying_ = false;
        if (!frame.drag_) {
            state.mirror_view_.reset();
        }
    }
    model_.Restore(std::move(state));
    if (mirror_->applying_) {
        FinishMirror(true);
    } else {
        view_->Update(model_.Get());
    }
}

/**
 * @brief Commit the exact surface on screen, or restore the entry state with no history.
 * @param apply True on Enter or Apply, false on Escape or Cancel.
 */
void AioController::FinishMirror(bool apply) {
    const auto& current = model_.Get();
    MeshReady   result{};
    if (apply) {
        const auto& ready = mirror_->ready_;
        if (!ready || ready->request_.domain_ != current.selection_ ||
            ready->request_.selected_ != current.parts_) {
            RequestMirror();
            return;
        }
        result         = ready->result_;
        result.ticket_ = ++mesh_ticket_;
    }
    auto state         = std::move(mirror_->before_);
    state.perspective_ = current.perspective_;
    state.menu_        = Menu::NONE;
    state.mesh_busy_   = apply;
    if (apply) {
        state.axis_        = current.axis_;
        state.positive_    = current.positive_;
        state.tolerance_   = current.tolerance_;
        state.selection_   = current.selection_;
        state.parts_       = current.parts_;
        state.handle_tool_ = MeshHandle::NONE;
        state.tool_        = current.tool_;
    }
    mirror_->stop_.request_stop();
    ++mirror_sequence_;
    mirror_next_.reset();
    mirror_.reset();
    model_.Restore(std::move(state));
    if (apply) {
        FinishMesh(result);
    } else {
        view_->Update(model_.Get());
    }
}
}
