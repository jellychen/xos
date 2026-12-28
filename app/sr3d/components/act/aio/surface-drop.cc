/**
 * @file surface-drop.cc
 * @brief Route native drag targets on compositors without absolute window coordinates.
 */

#include "windows.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Retain local sorting until a drop needs compositor-owned hit testing.
 * @param frame Window that received the original button press.
 * @param drag Latest sample in that window's logical coordinates.
 * @return Whether native drag events replace further pointer input.
 */
bool AioWindows::HandOff(Frame& frame, const TabDrag& drag) {
    const auto window = frame.Window();
    if (window->GetDesktopClientBounds()) {
        return false;
    }
    /*
     * A compositor with toplevel-drag support can carry a second window.
     * Older seats can still deliver a document to another application window.
     */
    const bool carry = window->SupportsSurfaceDrag();
    const bool sole  = frame.pages_.size() == 1;
    const int  index = frame.Index(drag.id_);
    if (index < 0 || (sole && !carry)) {
        return false;
    }
    const auto detached = carry && !sole ? CreateFrame(true, window->GetMetrics()) : nullptr;
    if (carry && !sole && !detached) {
        return false;
    }
    if (gesture_.id_ != drag.id_) {
        if (detached) {
            detached->Window()->Close();
        }
        return true;
    }
    const auto moving = detached ? detached->Window() : sole ? window : nullptr;
    const std::weak_ptr<WindowEvents> events = frame.events_;
    const auto                        deliver =
        [events, id = drag.id_](
            UI::Window::SurfaceDragPhase phase, std::weak_ptr<UI::Window> target, SkPoint point) {
            if (auto bus = events.lock()) {
                static_cast<void>(bus->TryPost(SurfaceDrop{id, phase, std::move(target), point}));
            }
        };
    if (!window->BeginSurfaceDrag(moving.get(), drag.grip_, deliver)) {
        if (detached) {
            detached->Window()->Close();
        }
        return false;
    }
    /*
     * The seat revokes pointer focus during handoff. Retire only the view's
     * capture so that its forthcoming CANCEL cannot discard the transaction.
     */
    frame.tabs_->CancelDrag(false);
    if (detached) {
        gesture_.floating_ = detached;
        Transfer(frame, index, *detached, 0, false);
    } else {
        Present(frame);
    }
    return true;
}

/**
 * @brief Resolve each target from the live frame list before previewing or committing.
 * @param frame Window that initiated this press.
 * @param event Target-local coordinates and compositor phase.
 */
void AioWindows::ReceiveDrop(Frame& frame, const SurfaceDrop& event) {
    using Phase = UI::Window::SurfaceDragPhase;
    if (gesture_.id_ != event.id_) {
        return;
    }
    if (event.phase_ == Phase::CANCEL) {
        CancelTransfer(frame);
        return;
    }
    const auto floating = gesture_.floating_.lock();
    auto&      source   = floating ? *floating : frame;
    const auto receiver = event.target_.lock();
    Frame*     target   = nullptr;
    /*
     * Do not accept a modal host, a removed surface or the moving window itself.
     * During previews ownership always stays with the document's current host.
     */
    for (const auto& other : frames_) {
        if (receiver && other->Window() == receiver && other != floating &&
            !receiver->IsInputBlocked() && !other->tabs_->Confirming() &&
            other->tabs_->AcceptsDrop(event.point_.y())) {
            target = other.get();
        }
        if (target != other.get() || target == &source) {
            other->tabs_->MarkDrop({});
        } else if (event.phase_ == Phase::PREVIEW) {
            other->tabs_->MarkDrop(event.point_.x(), source.tabs_->Title(event.id_));
        }
    }
    if (event.phase_ == Phase::PREVIEW) {
        return;
    }
    const int index = source.Index(event.id_);
    gesture_        = {};
    if (index < 0) {
        return;
    }
    if (target && target != &source) {
        Transfer(source, index, *target, target->tabs_->IncomingSlot(event.point_.x()));
    } else if (target == &source) {
        const int slot = source.tabs_->Insertion(event.point_.x());
        source.Reorder(index, slot - (slot > index));
        Present(source);
    } else if (!floating && frame.pages_.size() > 1) {
        if (auto host = CreateFrame(false, frame.Window()->GetMetrics())) {
            Transfer(frame, index, *host, 0);
        }
    } else if (floating) {
        static_cast<void>(floating->Window()->PerformFrameAction(UI::WindowFrameAction::ACTIVATE));
    }
}

}
