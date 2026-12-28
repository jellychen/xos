/** @file panel.h
 * @brief Per-window, dashboard-local placement independent of the CAD undo stack.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_SURFACE_PANEL_H
#define APP_SR3D_COMPONENTS_MODULE_SURFACE_PANEL_H

#include "../base/base.h"
#include <algorithm>
#include <cmath>

namespace XOS::Sr3d::Detail {
struct SurfacePanel {
    std::optional<SkPoint> command_, finder_;
    bool                   dragging_{};

    // Leave a small gutter around the card, the drawing rail and the bottom command bar.
    static SkPoint Clamp(SkPoint p, SkSize size, SkRect canvas, bool badge = false) {
        const float right  = std::max(canvas.left(), canvas.right() - size.width() - 8.f);
        const float bottom = std::max(canvas.top(), canvas.bottom() - size.height() - 8.f);
        const float left   = std::min(right, canvas.left() + kCanvasInset + 52.f);
        const float top    = std::min(bottom, canvas.top() + 8.f);
        const float limit  = std::max(top, bottom - kCanvasInset - kToolbarHeight);
        float       x      = std::clamp(std::round(p.x()), left, right);
        float       y      = std::clamp(std::round(p.y()), top, limit);
        // The axis widget lives above the workspace. Slide along the closer free edge.
        constexpr float clearance = kCanvasInset + kGizmoSize + 8.f;
        const float     beside    = canvas.right() - clearance - size.width();
        const float     below     = canvas.top() + clearance;
        if (x > beside && y < below) {
            if (beside >= left && (below > limit || x - beside <= below - y)) {
                x = beside;
            } else if (below <= limit) {
                y = below;
            } else if (beside >= canvas.left()) {
                x = beside;
            }
        }
        // Reserve the raised topology counter above the bottom bar when it fits.
        const float aboveCount = canvas.bottom() - kCanvasInset - kToolbarHeight / 2.f -
                                 40.f - 10.f - 6.f - size.height();
        if (x + size.width() > canvas.right() - kCanvasInset - 248.f &&
            aboveCount >= (x > beside ? below : top)) {
            y = std::min(y, aboveCount);
        }
        // Preserve the exit button of the temporary workplane in the top center.
        if (badge && x < canvas.centerX() + 100.f && x + size.width() > canvas.centerX() - 100.f) {
            y = std::max(y, std::min(limit, canvas.top() + 50.f));
        }
        return {x, y};
    }

    // Keep the entire handle (up to 52 points) and its pick radius reachable.
    // Prefer the current side. On narrow canvases compare the available corners.
    static SkPoint
    Place(SkPoint proposed, SkSize size, SkRect canvas, bool badge, std::optional<SkPoint> grip) {
        auto best = Clamp(proposed, size, canvas, badge);
        if (!grip) {
            return best;
        }
        constexpr float margin    = 68.f;
        auto            clearance = [&](SkPoint p) {
            const float dx = std::max({p.x() - grip->x(), grip->x() - p.x() - size.width(), 0.f});
            const float dy = std::max({p.y() - grip->y(), grip->y() - p.y() - size.height(), 0.f});
            return std::min(margin, std::hypot(dx, dy));
        };
        float score = clearance(best);
        if (score == margin) {
            return best;
        }
        const auto initial = best;
        float      travel  = 0;
        for (float x : {initial.x(), canvas.left(), canvas.right()}) {
            for (float y : {initial.y(), canvas.top(), canvas.bottom()}) {
                const auto  p        = Clamp({x, y}, size, canvas, badge);
                const float space    = clearance(p);
                const float distance = std::hypot(p.x() - initial.x(), p.y() - initial.y());
                if (space > score || (space == score && distance < travel)) {
                    best   = p;
                    score  = space;
                    travel = distance;
                }
            }
        }
        return best;
    }

    // Keep manual placement when possible. Slide just far enough to expose both grips.
    static SkPoint
    AvoidHandles(SkPoint point, SkSize size, SkRect canvas, bool badge, SkRect handles) {
        auto covered = [&](SkPoint p) {
            auto rect = SkRect::MakeXYWH(p.x(), p.y(), size.width(), size.height());
            return rect.intersect(handles) ? rect.width() * rect.height() : 0.f;
        };
        auto  best = point;
        float area = covered(point);
        if (area == 0) {
            return point;
        }
        float travel = 0;
        for (float x :
             {point.x(), std::floor(handles.left() - size.width()), std::ceil(handles.right())}) {
            for (float y :
                 {point.y(),
                  std::floor(handles.top() - size.height()),
                  std::ceil(handles.bottom())}) {
                const auto  candidate = Clamp({x, y}, size, canvas, badge);
                const float overlap   = covered(candidate);
                const float distance =
                    std::hypot(candidate.x() - point.x(), candidate.y() - point.y());
                if (overlap < area || (overlap == area && distance < travel)) {
                    best   = candidate;
                    travel = distance;
                    area   = overlap;
                }
            }
        }
        return best;
    }

    static void Move(UI::Element& overlay, SkPoint point) {
        overlay.EditLayout([point](YGNodeRef node) {
            YGNodeStyleSetPosition(node, YGEdgeBottom, YGUndefined);
            YGNodeStyleSetPosition(node, YGEdgeTop, point.y());
            YGNodeStyleSetPosition(node, YGEdgeLeft, point.x());
        });
    }

    static SkRect Bind(
        const std::shared_ptr<SurfacePanel>& memory,
        UI::ElementGroup&                    tree,
        SkSize                               size,
        SkRect                               canvas,
        bool                                 finder,
        const Dispatch&                      send,
        std::optional<SkPoint>                pivot = {},
        SkRect                               handles = SkRect::MakeEmpty()) {
        auto overlay = tree.FindViewById("mode-overlay");
        auto grip    = tree.FindViewById("cad-grip");
        if (!overlay || !grip) {
            return SkRect::MakeEmpty();
        }
        memory->dragging_ = false;
        const auto& saved = finder ? memory->finder_ : memory->command_;
        // Both first placement and restore depend on the actual height after translation,
        // collapse and changes to the list of available commands.
        tree.Layout(size);
        const auto bounds = overlay->GetBounds();
        const auto proposed =
            saved ? SkPoint::Make(canvas.left() + saved->x(), canvas.top() + saved->y())
                  : SkPoint::Make(bounds.left(), bounds.top());
        const bool badge = bool(tree.FindViewById("cad-workplane"));
        const auto card = SkSize::Make(bounds.width(), bounds.height());
        auto point = Place(proposed, card, canvas, badge, finder || saved ? std::nullopt : pivot);
        if (!finder) point = AvoidHandles(point, card, canvas, badge, handles);
        if (point.x() != bounds.left() || point.y() != bounds.top()) {
            Move(*overlay, point);
        }
        overlay->SetPointerHandler([finder, send](const UI::PointerEvent& event) {
            if (finder && event.type_ == UI::PointerEvent::Type::SCROLL && event.scroll_y_ != 0) {
                send(Command::SURFACE_NEXT, event.scroll_y_ < 0 ? 1 : -1);
            }
            return true;
        });
        grip->SetCursorStyle("grab");
        grip->SetPointerHandler(DragHandler(memory, *overlay, *grip, canvas, finder, send, badge));
        // Move updates Yoga style. GetBounds still refers to the previous layout here.
        return SkRect::MakeXYWH(point.x() - canvas.left(), point.y() - canvas.top(),
                                bounds.width(), bounds.height());
    }

    static UI::Element::PointerHandler DragHandler(
        const std::shared_ptr<SurfacePanel>& memory,
        UI::Element&                         overlay,
        UI::Element&                         grip,
        SkRect                               canvas,
        bool                                 finder,
        const Dispatch&                      send,
        bool                                 badge = false) {
        return [memory,
                badge,
                weak   = overlay.weak_from_this(),
                handle = grip.weak_from_this(),
                canvas,
                finder,
                send,
                origin = SkPoint{},
                grab   = SkPoint{}](const UI::PointerEvent& event) mutable {
            using Type = UI::PointerEvent::Type;
            auto panel = weak.lock();
            if (!panel) {
                return false;
            }
            const auto rect = panel->GetBounds();
            if (event.type_ == Type::DOWN && event.button_ == UI::PointerEvent::Button::PRIMARY) {
                origin            = {rect.left(), rect.top()};
                grab              = {event.x_, event.y_};
                memory->dragging_ = true;
                if (auto h = handle.lock()) {
                    h->SetCursorStyle("grabbing");
                }
                return true;
            }
            if (!memory->dragging_ || event.type_ == Type::SCROLL) {
                return false;
            }
            if (event.type_ == Type::MOVE || event.type_ == Type::UP) {
                auto point = Clamp(
                    {rect.left() + event.x_ - grab.x(), rect.top() + event.y_ - grab.y()},
                    SkSize::Make(rect.width(), rect.height()),
                    canvas,
                    badge);
                Move(*panel, point);
                if (event.type_ == Type::UP) {
                    (finder ? memory->finder_ : memory->command_) =
                        SkPoint::Make(point.x() - canvas.left(), point.y() - canvas.top());
                }
            }
            if (event.type_ == Type::UP || event.type_ == Type::CANCEL) {
                memory->dragging_ = false;
                if (auto h = handle.lock()) {
                    h->SetCursorStyle("grab");
                }
                if (event.type_ == Type::CANCEL) {
                    Move(*panel, origin);
                } else {
                    send(Command::SURFACE_END, 0);
                }
            }
            return true;
        };
    }
};
}
#endif
