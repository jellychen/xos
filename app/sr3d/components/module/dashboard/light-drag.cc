/**
 * @file light-drag.cc
 * @brief Connect the selected Nerion guide to the dashboard's window-local lighting bus.
 */
#include "renderer.h"
#include "light-source.h"
#include "placement.h"
#include "components/nerion/renderable/transformer.h"
#include "components/nerion/scene/group.h"
#include "app/sr3d/event/light-placement.h"
#include "app/sr3d/event/light-preview.h"
#include "components/nerion/renderable/light-gizmo.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Match hover feedback and presses against the same projected shapes.
 * @param point Logical viewport point.
 * @param size Current logical viewport dimensions.
 * @return Captured gesture or nearest available light control.
 */
std::optional<LightFeedback> DashboardRenderer::LightAt(SkPoint point, SkSize size) const {
    using Kind = Nerion::LightGrip::Kind;
    if (!camera_ || size.isEmpty() || !input_.light_guides_ || !input_.enabled_ || input_.busy_ ||
        light_guides_.empty() || input_.tool_ == ViewportTool::HAND ||
        input_.tool_ == ViewportTool::MEASURE || press_) {
        return {};
    }
    const int   index = input_.active_light_;
    const auto& lamps = input_.lighting_.lamps_;
    if (light_motion_) {
        const auto& motion = *light_motion_;
        if (std::size_t(motion.index_) >= lamps.size()) {
            return {};
        }
        return LightFeedback{
            motion.grip_,
            lamps[motion.index_],
            motion.index_,
            motion.dragging_,
            motion.index_ == index};
    }
    const Nerion::Vec2 pixel{point.x(), point.y()};
    if (light_start_ && std::size_t(index) < lamps.size()) {
        return LightFeedback{
            {Kind::POSITION, {pixel.x_, pixel.y_}},
            lamps[index], index, true
        };
    }
    if (transformer_->Active() != Nerion::ControlHandle::NONE) {
        return {};
    }
    if (const auto symbol = PickLight(point, size)) {
        return symbol;
    }
    if (std::size_t(index) >= light_guides_.size() || !light_guides_[index]->visible_) {
        return {};
    }
    const Nerion::Detail::CameraViewport view{
        *camera_, size.width() / size.height(), {size.width(), size.height()}
    };
    const auto& guide = light_guides_[index];
    if (const auto grip = guide->PickGrip(view, pixel)) {
        return LightFeedback{*grip, lamps[index], index};
    }
    // Use the same hit path for captions and presses when a rim crosses an axis.
    const auto handle = transformer_->Pick(
        *camera_, {int(std::round(size.width())), int(std::round(size.height()))}, pixel);
    if (handle != Nerion::ControlHandle::NONE) {
        return LightFeedback{
            {Kind::POSITION, {pixel.x_, pixel.y_}},
            lamps[index], index, false, true, handle
        };
    }
    if (const auto edge = guide->PickBoundary(view, pixel)) {
        return LightFeedback{*edge, lamps[index], index};
    }
    return {};
}

/**
 * @brief Keep one capture even when a preview regenerates the lighting geometry.
 * @param event Primary canvas pointer sample.
 * @param size Logical viewport dimensions.
 * @return Whether the lamp claimed this gesture.
 */
bool DashboardRenderer::DragLight(const UI::PointerEvent& event, SkSize size) {
    using Type = UI::PointerEvent::Type;
    using Kind = Nerion::LightGrip::Kind;
    const Nerion::Vec2 point{event.x_, event.y_};
    if (event.type_ == Type::DOWN) {
        const auto hit = LightAt({event.x_, event.y_}, size);
        if (!hit || hit->dragging_ || hit->handle_ != Nerion::ControlHandle::NONE) {
            return false;
        }
        handle_motion_.Start(point);
        auto& motion    = light_motion_.emplace(LightMotion{
            hit->lamp_, hit->grip_, {event.x_, event.y_}
        });
        motion.index_   = hit->index_;
        motion.snap_    = input_.snap_mm_;
        motion.precise_ = event.extend_selection_;
        if (motion.grip_.kind_ == Kind::AIM) {
            motion.CapturePlane({
                *camera_, size.width() / size.height(), {size.width(), size.height()}
            });
        }
        return true;
    }
    if (!light_motion_ || (event.type_ != Type::MOVE && event.type_ != Type::UP)) {
        return false;
    }
    auto&      motion = *light_motion_;
    const bool commit = event.type_ == Type::UP;
    const int  index  = motion.index_;
    const auto kind   = motion.grip_.kind_;

    // Keep the press captured so a slip on a symbol cannot move a lamp or start a marquee.
    const float travel = std::hypot(event.x_ - motion.start_.x, event.y_ - motion.start_.y);
    if (kind == Kind::POSITION) {
        const bool selected = index == input_.active_light_;
        const bool focus    = selected && motion.grip_.proxy_;
        const bool click    = travel < 4.f;
        if (commit || !click) {
            light_motion_.reset();
        }
        if (commit && click) {
            if (const auto bus = events_.lock(); bus && (!selected || focus)) {
                ActionPublisher(bus)(
                    focus ? Command::VIEW_FRAME : Command::PICK_LIGHT, focus ? 0 : index);
            }
        }
        return true;
    }
    if (!motion.dragging_ && travel < (kind == Kind::AIM ? 3.f : 1.f)) {
        if (commit) {
            light_motion_.reset();
        }
        return true;
    }
    motion.dragging_ = true;
    motion.precise_ |= event.extend_selection_;
    const auto target   = handle_motion_.Move(point, event.extend_selection_);
    const auto original = motion.lamp_;
    auto       lamp     = motion.Evaluate({target.x_, target.y_});
    // A single mesh query at release keeps dense print meshes out of the pointer loop.
    if (commit && kind == Kind::AIM && !motion.precise_ && lamp != original) {
        // Preserve the initial grab offset when the user catches the edge of the reticle.
        const auto offset =
            motion.grip_.proxy_ ? glm::vec2{} : motion.grip_.center_ - motion.start_;
        if (const auto hit = SurfaceHit({target.x_ + offset.x, target.y_ + offset.y}, size)) {
            lamp = motion.Aim(*hit);
        }
    }
    if (commit) {
        light_motion_.reset();
    }
    PublishLight(index, original, lamp, commit);
    return true;
}

/**
 * @brief Restore the pressed lamp before a selection, camera or workspace change.
 */
bool DashboardRenderer::CancelLight() {
    if (!light_start_ && !light_motion_) {
        return false;
    }
    if (light_start_) {
        transformer_->Cancel();
    }
    if (light_motion_) {
        const auto original = light_motion_->lamp_;
        const int  index    = light_motion_->index_;
        light_motion_.reset();
        if (index == input_.active_light_) {
            PublishLight(index, original, original, false);
        }
    }
    return true;
}

/**
 * @brief Convert a constrained world translation into the document's lighting coordinates.
 * @param stage Native pointer transaction boundary.
 */
void DashboardRenderer::TransformLight(Nerion::EditorControl::Stage stage) {
    using Stage = Nerion::EditorControl::Stage;
    if (stage == Stage::BEGIN) {
        light_start_ = input_.lighting_.lamps_.at(input_.active_light_);
        return;
    }
    if (!light_start_) {
        return;
    }
    const auto original = *light_start_;
    auto&      position = light_pivot_->position_;
    if (input_.enabled_ && input_.snap_mm_ && stage == Stage::CHANGE) {
        const auto from = LightUnits::Source(original).position_;
        const auto snapped =
            SnapTravel({from.x_, from.y_, from.z_}, {position.x_, position.y_, position.z_});
        position.Set(snapped[0], snapped[1], snapped[2]);
    }
    const auto lamp =
        stage == Stage::CANCEL ? original : LightUnits::Translated(original, position);
    if (stage != Stage::CHANGE) {
        light_start_.reset();
        position = LightUnits::Source(lamp).position_;
    }
    PublishLight(input_.active_light_, original, lamp, stage == Stage::END);
}

/**
 * @brief Share the same preview and undo path for native translation and property grips.
 * @param index Captured light index.
 * @param original Captured document state.
 * @param lamp Evaluated lamp for this sample.
 * @param commit True at the end of a successful gesture.
 */
void DashboardRenderer::PublishLight(
    int         index,
    const Lamp& original,
    const Lamp& lamp,
    bool        commit) {
    const auto bus = events_.lock();
    if (!bus || index < 0 || std::size_t(index) >= input_.lighting_.lamps_.size()) {
        return;
    }
    if (lamp != input_.lighting_.lamps_[index]) {
        LightPreview preview{input_.lighting_, index};
        preview.lighting_.lamps_[index] = lamp;
        bus->Publish(preview);
    }
    if (commit && original != lamp) {
        bus->Publish(LightPlacement{index, original, lamp});
    }
}
}
