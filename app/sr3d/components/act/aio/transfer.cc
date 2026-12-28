/**
 * @file transfer.cc
 * @brief Use native desktop coordinates only at the window boundary. The strip stays in points.
 */
#include "windows.h"
#include <algorithm>
#include <cmath>

namespace XOS::Sr3d::Detail {
namespace {
struct Placement {
    SkRect bounds_;
    float  scaleX_, scaleY_;

    static std::optional<Placement> Read(const UI::Window& window) {
        const auto metrics = window.GetMetrics();
        const auto rect    = window.GetDesktopClientBounds();
        if (!metrics.IsDrawable() || !rect || rect->isEmpty()) {
            return {};
        }
        return Placement{
            *rect,
            rect->width() / metrics.GetLogicalWidth(),
            rect->height() / metrics.GetLogicalHeight()};
    }

    SkPoint Desktop(SkPoint point) const {
        return {bounds_.left() + point.x() * scaleX_, bounds_.top() + point.y() * scaleY_};
    }

    SkPoint Client(SkPoint point) const {
        return {(point.x() - bounds_.left()) / scaleX_, (point.y() - bounds_.top()) / scaleY_};
    }
};
}

/**
 * @brief Update document navigation in place without touching renderers or history.
 * @param from Current index in the live document vector.
 * @param to Final index after removing the dragged document.
 */
void AioWindows::Frame::Reorder(int from, int to) {
    if (from < 0 || to < 0 || from == to || std::max(from, to) >= static_cast<int>(pages_.size())) {
        return;
    }
    auto first = pages_.begin() + std::min(from, to);
    auto last  = pages_.begin() + std::max(from, to) + 1;
    std::rotate(first, from < to ? first + 1 : last - 1, last);
}

/**
 * @brief Restore the document, active page and window origin captured by the current drag.
 * @param frame Source window that still owns the press.
 */
void AioWindows::CancelTransfer(Frame& frame) {
    auto floating = gesture_.floating_.lock();
    for (auto& other : frames_) {
        other->tabs_->MarkDrop({});
    }
    const auto transaction = std::exchange(gesture_, {});
    if (transaction.home_) {
        const auto home = *transaction.home_;
        frame.Window()->SetDesktopPosition(int(std::round(home.x())), int(std::round(home.y())));
    } else if (floating && !floating->pages_.empty()) {
        Transfer(*floating, 0, frame, transaction.index_, false);
    } else if (transaction.id_) {
        frame.Reorder(frame.Index(transaction.id_), transaction.index_);
    }
    const int old = frame.Index(transaction.previous_);
    if (old >= 0) {
        Activate(frame, frame.pages_[old].get());
    }
    if (!transaction.preview_.expired() || transaction.home_) {
        static_cast<void>(frame.Window()->BringToTop());
    }
}

/**
 * @brief Sort on each crossed midpoint and keep the original host in charge of capture.
 * @param frame Native window where the press started.
 * @param drag Pointer sample or a zero identifier to roll back the gesture.
 * @param drop Whether the button has been released.
 */
void AioWindows::Drag(Frame& frame, const TabDrag& drag, bool drop) {
    if (!drag.id_) {
        CancelTransfer(frame);
        return;
    }
    auto floating = gesture_.floating_.lock();
    if (gesture_.id_ && gesture_.id_ != drag.id_) {
        return;
    }
    auto&      source  = floating ? *floating : frame;
    const int  index   = source.Index(drag.id_);
    Frame*     target  = nullptr;
    auto       point   = drag.point_;
    const bool reenter = floating && TabLayout::ShouldReattach(point.y());
    if (index < 0) {
        gesture_ = {};
        return;
    }
    if (!gesture_.id_) {
        gesture_ = {.id_ = drag.id_, .previous_ = frame.current_->id_, .index_ = index};
        /*
         * Latch ownership once. Tearing one of two tabs out also leaves one
         * document behind, but its original host must never start following.
         */
        if (frame.pages_.size() == 1) {
            if (const auto bounds = frame.Window()->GetDesktopClientBounds()) {
                gesture_.home_ = SkPoint::Make(bounds->left(), bounds->top());
            }
        }
    }
    const bool carry = gesture_.home_.has_value();
    const bool sort  = !carry && !floating && !TabLayout::ShouldDetach(drag.grip_.y(), point.y());
    const bool inside =
        point.x() >= 0 && point.x() < frame.Window()->GetMetrics().GetLogicalWidth();
    const auto origin =
        sort && inside ? std::optional<Placement>{} : Placement::Read(*frame.Window());
    /*
     * A positionless desktop delivers native drag-enter and drop coordinates
     * rather than client origins. Keep ordinary same-strip sorting local.
     */
    if (!origin && !drop && !floating && (!inside || !sort || frame.pages_.size() == 1) &&
        HandOff(frame, drag)) {
        return;
    }
    if (carry && origin && !drop) {
        /*
         * The captured pointer is relative to the moving client. Use the
         * current frame on each sample to preserve the original grab point.
         */
        const auto top = origin->Desktop({point.x() - drag.grip_.x(), point.y() - drag.grip_.y()});
        frame.Window()->SetDesktopPosition(int(std::round(top.x())), int(std::round(top.y())));
    }
    if ((sort || reenter) && inside) {
        target = &frame;
    } else if (origin) {
        const auto desktop = origin->Desktop(point);
        for (auto it = frames_.rbegin(); it != frames_.rend(); ++it) {
            auto& other = **it;
            if (&other == &frame || &other == floating.get() || other.Window()->IsInputBlocked() ||
                other.tabs_->Confirming()) {
                continue;
            }
            const auto placement = Placement::Read(*other.Window());
            if (placement && placement->bounds_.contains(desktop.x(), desktop.y())) {
                const auto local = placement->Client(desktop);
                if (other.tabs_->AcceptsDrop(local.y())) {
                    point  = local;
                    target = &other;
                }
                break;
            }
        }
    }
    /*
     * A horizontal overshoot clamps to the first or last slot. Only an explicit
     * hit on a different strip should take precedence over same-window sorting.
     */
    if (!target && sort) {
        target = &frame;
    }
    /*
     * Show the receiving strip above the moving window without stealing its
     * capture. Raise only on transitions so motion never churns native z-order.
     */
    const auto preview = target && target != &frame ? target->Window() : nullptr;
    if (!drop && preview != gesture_.preview_.lock()) {
        if (preview) {
            static_cast<void>(preview->BringToTop());
        } else {
            static_cast<void>((target ? target : &source)->Window()->BringToTop());
        }
        gesture_.preview_ = preview;
    }
    if (target == &frame && !floating) {
        auto* document = frame.pages_[index].get();
        if (frame.current_ != document) {
            Activate(frame, document);
        }
        /*
         * The strip retains its starting layout. The controller tracks the
         * moving document by ID, so dragging back never compounds an offset.
         */
        frame.Reorder(index, frame.tabs_->SortIndex(point.x(), drag.id_, index));
    }
    for (auto& other : frames_) {
        if (other.get() != target) {
            other->tabs_->MarkDrop({});
        } else if (target == &source) {
            other->tabs_->MarkDrop(drop ? std::nullopt : std::optional<float>(point.x()));
        } else if (!drop && target != &frame) {
            other->tabs_->MarkDrop(point.x(), source.tabs_->Title(drag.id_));
        }
    }
    if (target == &frame && !floating) {
        if (drop) {
            gesture_ = {};
            Present(frame);
            frame.tabs_->Settle(point.x());
        }
        return;
    }
    if (target) {
        if (drop) {
            gesture_ = {};
            Transfer(source, index, *target, target->tabs_->IncomingSlot(point.x()));
        } else if (floating && target == &frame) {
            const int slot = frame.tabs_->IncomingSlot(point.x());
            gesture_.floating_.reset();
            Transfer(*floating, index, frame, slot, false);
        }
        return;
    }
    if (carry) {
        if (drop) {
            gesture_ = {};
        }
        return;
    }
    if (!floating && frame.pages_.size() > 1) {
        /*
         * Position-aware backends can present a non-activating host while
         * leaving capture on the source. Otherwise defer placement until drop.
         */
        if (!drop && !origin) {
            return;
        }
        floating = CreateFrame(!drop, frame.Window()->GetMetrics());
        if (!floating) {
            if (drop) {
                gesture_ = {};
                Present(frame);
            }
            return;
        }
        /*
         * Mapping a floating window may trigger a focus change on desktop
         * shells that decline non-activating presentation.
         */
        if (!drop && gesture_.id_ != drag.id_) {
            floating->Window()->Close();
            return;
        }
        gesture_.floating_ = floating;
        Transfer(frame, index, *floating, 0, false);
    }
    /*
     * Never reposition the original multi-tab window, even on the final drop.
     */
    if (origin && floating) {
        const auto top = origin->Desktop({point.x() - drag.grip_.x(), point.y() - drag.grip_.y()});
        floating->Window()->SetDesktopPosition(int(std::round(top.x())), int(std::round(top.y())));
    }
    if (drop) {
        gesture_ = {};
        if (floating) {
            static_cast<void>(
                floating->Window()->PerformFrameAction(UI::WindowFrameAction::ACTIVATE));
        } else {
            frame.tabs_->Settle(drag.point_.x());
        }
    }
}

/**
 * @brief Move one live document across hosts, retaining its renderer state and undo stack.
 * @param from Source window.
 * @param index Current document index in the source.
 * @param to Distinct destination window.
 * @param insert Boundary in the destination before insertion.
 * @param raise Whether to bring the destination forward after release.
 */
void AioWindows::Transfer(Frame& from, int index, Frame& to, int insert, bool raise) {
    const bool current = from.current_ == from.pages_[index].get();
    if (current) {
        Activate(from, nullptr);
    }
    auto document = std::move(from.pages_[index]);
    from.pages_.erase(from.pages_.begin() + index);
    if (!from.pages_.empty()) {
        if (current) {
            Activate(from, from.pages_[std::min(index, int(from.pages_.size()) - 1)].get());
        } else {
            Present(from);
        }
    }
    to.tabs_->Dismiss();
    auto* page = document.get();
    insert     = std::clamp(insert, 0, int(to.pages_.size()));
    to.pages_.insert(to.pages_.begin() + insert, std::move(document));
    Activate(to, page);
    if (raise) {
        static_cast<void>(to.Window()->PerformFrameAction(UI::WindowFrameAction::ACTIVATE));
    }
    if (from.pages_.empty()) {
        from.Window()->Close();
    }
}
}
