/**
 * @file edge-gesture.cc
 * @brief Distinguish a modified edge click from camera motion and fine wheel input.
 */
#include "renderer.h"
#include "c.h"
#include <algorithm>
#include <cmath>

namespace XOS::Sr3d::Detail {

/**
 * @brief Route loop counts and modified clicks before camera navigation.
 * @param event Local pointer sample.
 * @param size Canvas size in points.
 * @param camera Controller receiving a deferred modified drag.
 * @return True if the gesture belongs to topology editing.
 */
bool DashboardRenderer::EdgeGesture(
    const UI::PointerEvent& event,
    SkSize                  size,
    CameraController&       camera) {
    using Type   = UI::PointerEvent::Type;
    using Source = UI::PointerEvent::ScrollSource;
    const bool editing = input_.edit_ && input_.domain_ == 1 && !input_.busy_ &&
                         !input_.locked_ && camera_ && !size.isEmpty() &&
                         input_.tool_ != ViewportTool::HAND;
    const auto tool    = input_.handle_tool_;
    const bool loop    = tool == MeshHandle::LOOP_CUT;
    const bool profile = tool == MeshHandle::BEVEL || tool == MeshHandle::ROUND;
    if (event.type_ == Type::SCROLL) {
        /*
         * A shortcut can arm a cut under a stationary pointer. Resolve its
         * first sample before choosing the owner of a trackpad contact.
         */
        if (editing && loop && !cut_pressed_ && event.scroll_source_ != Source::MOMENTUM &&
            (!cut_cursor_ || cut_cursor_->x() != event.x_ || cut_cursor_->y() != event.y_)) {
            PreviewLoop(SkPoint::Make(event.x_, event.y_), size, event.extend_selection_, false);
        }
        const bool hit = editing && ((loop && preview_lines_) ||
                                     (profile && event.extend_selection_));
        const auto step = edit_scroll_.Step(event, hit);
        if (!step) {
            return false;
        }
        if (*step && editing && (loop || profile)) {
            if (const auto bus = events_.lock()) {
                ActionPublisher(bus)(Command::MESH_SEGMENTS, *step);
            }
        }
        return true;
    }
    if (!editing) {
        control_press_.reset();
        return false;
    }
    if (event.type_ == Type::CANCEL || event.type_ == Type::DOWN) {
        control_press_.reset();
    }
    if (event.type_ == Type::DOWN && event.button_ == UI::PointerEvent::Button::PRIMARY &&
        event.control_ && tool != MeshHandle::LOOP_CUT) {
        camera.Finish();
        control_press_ = event;
        edge_click_    = {};
        return true;
    }
    if (!control_press_ || (event.type_ != Type::MOVE && event.type_ != Type::UP)) {
        return false;
    }
    const auto down = *control_press_;
    if (std::hypot(event.x_ - down.x_, event.y_ - down.y_) >= 4) {
        control_press_.reset();
        camera.Pointer(down, size);
        return false;
    }
    if (event.type_ == Type::UP) {
        control_press_.reset();
        press_ = SkPoint::Make(down.x_, down.y_);
        box_   = false;
        const PartPick hit{input_.active_, 1, HitParts(size), false, MeshAction::LOOP};
        press_.reset();
        if (const auto bus = events_.lock(); bus && !hit.ids_.empty()) {
            bus->Publish(hit);
        }
    }
    return true;
}
}
