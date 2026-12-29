/**
 * @file element-host-popup.cc
 * @brief Places and draws transient popup content in logical window coordinates.
 */

#include "element-host.h"

#include "anchored-popup-state.h"
#include "common/container/inlined-vector.h"
#include "../../backend/application.h"
#include "../../backend/window-options.h"
#if defined(_WIN32)
#include "../../backend/platform/windows/win32-frame-paint.h"
#endif

#include "include/core/SkCanvas.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace XOS::UI {
namespace {

/**
 * @brief Text, formats and tokens used by this implementation.
 */
constexpr char kOptions[] = "Options";

}

/**
 * @brief Borrow the application while a popup owner can still receive native events.
 * @return UI scheduler, or null after close or for a standalone host.
 */
Application* ElementHost::GetApplication() const noexcept {
    return window_->IsClosed() ? nullptr : window_->application_;
}

namespace {

/**
 * @brief Validate an anchored popup's logical size for opening or resizing.
 * @param size Requested extent. Zero width follows the anchor.
 * @return True when both dimensions are finite and height is positive.
 */
bool IsValidPopupSize(SkSize size) noexcept {
    return std::isfinite(size.width()) && size.width() >= 0 && std::isfinite(size.height()) &&
           size.height() > 0;
}

}

/**
 * @brief Install a detached popup after confirming there is a visible anchor and usable room.
 * @param anchor Visible owner in this host's main tree.
 * @param content Detached popup content.
 * @param preferredSize Requested width and height in logical pixels.
 * @param useToolWindow Whether the backend may open a separate nonactivating window.
 * @param origin Optional popup origin relative to the anchor.
 * @param beside True to open alongside the anchor instead of below it.
 * @param renderMode Renderer requested by the independent popup window.
 * @param gap Logical clearance applied along the placement axis in either direction.
 * @return True when the new root is attached.
 */
bool ElementHost::OpenPopup(
    Element&                 anchor,
    std::shared_ptr<Element> content,
    SkSize                   preferredSize,
    bool                     useToolWindow,
    std::optional<SkPoint>   origin,
    bool                     beside,
    RenderMode               renderMode,
    float                    gap) {
    if (!IsDetachedRoot(content.get()) || window_->IsClosed() || window_->IsInputBlocked() ||
        !IsValidPopupSize(preferredSize) || (origin && !origin->isFinite()) ||
        !std::isfinite(gap) || gap < 0 || gap > 64) {
        return false;
    }
    auto next                 = std::make_shared<Detail::AnchoredPopupState>();
    next->anchor_             = anchor.weak_from_this();
    next->content_            = std::move(content);
    next->preferred_size_     = preferredSize;
    next->origin_             = origin;
    next->beside_             = beside;
    next->gap_                = gap;
    next->had_keyboard_focus_ = window_->HasNativeKeyboardFocus();
    const bool nativePopup =
        useToolWindow && window_->application_ && window_->SupportsNativeToolPopup();
    const auto canPlace = [&] {
        return nativePopup ? GetToolPopupPlacement(*next).has_value() : PlacePopup(*next);
    };
    if (!canPlace()) {
        return false;
    }
    if (popup_) {
        ClosePopup();
        if (popup_ || window_->IsClosed() || window_->IsInputBlocked() || !canPlace()) {
            return false;
        }
    }

    if (nativePopup) {
        const auto placement        = GetToolPopupPlacement(*next);
        const auto initialDimension = [](float size) {
            return static_cast<int>(std::clamp(std::ceil(size), 1.f, 16384.f));
        };
        auto popupWindow = window_->application_->OpenWindow({
            .title_           = kOptions,
            .width_           = initialDimension(placement->size_.width()),
            .height_          = initialDimension(placement->size_.height()),
            .resizable_       = false,
            .borderless_      = true,
            .draggable_       = false,
            .closable_        = false,
            .owner_           = window_,
            .render_mode_     = renderMode,
            .popup_placement_ = placement,
            .frame_dark_      = window_->GetAppearance().dark_,
        });
        if (!popupWindow) {
            return false;
        }
        next->native_host_ = Attach(popupWindow, next->content_);
        if (popup_ || !next->native_host_) {
            popupWindow->Close();
            return false;
        }
        next->native_host_->root_direction_ = anchor.GetWritingDirection();
    } else {
        next->content_->SetHost(this);
        InvalidateAccessibilityTree();
    }
    popup_ = next;
    CancelScroll();
    RetirePointerInput();
    Invalidate();
    return popup_ == next;
}

/**
 * @brief Store a size without changing the transform of the last painted popup.
 * @param anchor Requested owner.
 * @param preferredSize New preferred logical extent.
 * @return True for a valid size and matching owner.
 */
bool ElementHost::ResizePopup(const Element& anchor, SkSize preferredSize) {
    if (!OwnsPopup(anchor) || !IsValidPopupSize(preferredSize)) {
        return false;
    }
    if (popup_->preferred_size_ != preferredSize) {
        popup_->preferred_size_ = preferredSize;

        /*
         * Placement and input coordinates change together when the popup is painted.
         */
        Invalidate();
    }
    return true;
}

/**
 * @brief Close the overlay, cancel input inside it and restore the anchor's focus.
 * @param restoreFocus True when focus inside the popup should return to its owner.
 */
void ElementHost::ClosePopup(bool restoreFocus) {
    if (!popup_) {
        return;
    }
    auto       previous = std::exchange(popup_, {});
    const auto anchor   = previous->anchor_.lock();
    if (anchor) {
        /*
         * Mark cached indicators stale before the next paint, including host-driven dismissal.
         */
        anchor->MarkPaintDirty();
    }
    if (previous->native_host_) {
        /*
         * xdg-shell popup roles must be dismissed in reverse stack order.
         */
        previous->native_host_->ClosePopup(false);
        previous->native_host_->window_->Close();
        Invalidate();
        return;
    }
    previous->content_->SetHost(nullptr);
    previous->content_->StopAnimationTree();
    InvalidateAccessibilityTree();
    const auto isInside = [&](const Element* leaf) {
        for (auto* view = leaf; view; view = view->parent_) {
            if (view == previous->content_.get()) {
                return true;
            }
        }
        return false;
    };
    const auto session       = focus_session_;
    const bool focusedInside = isInside(focused_.lock().get());
    Invalidate();
    RetireSubtreeInput(*previous->content_);
    if (focusedInside && focus_session_ == session) {
        auto* target =
            restoreFocus && !popup_ && anchor ? anchor->GetProgrammaticFocusTarget() : nullptr;
        if (!target || !SetFocus(target->weak_from_this().lock())) {
            SetFocus({});
        }
    }
}

/**
 * @brief Query ownership of the one attached popup.
 * @param anchor Candidate owner.
 * @return True while this popup belongs to the candidate.
 */
bool ElementHost::OwnsPopup(const Element& anchor) const noexcept {
    return popup_ && popup_->anchor_.lock().get() == &anchor &&
           (!popup_->native_host_ || !popup_->native_host_->window_->IsClosed());
}

/**
 * @brief Compute the anchor's clipped rectangle without remeasuring the main tree.
 * @param anchor Main-tree element requesting popup placement.
 * @param nativeBounds Optional unclipped bounds for native children that support scale and
 * translation.
 * @return Visible window-local bounds, or no value when hidden, detached or offscreen.
 */
std::optional<SkRect> ElementHost::GetVisibleAnchor(const Element& anchor, SkRect* nativeBounds)
    const noexcept {
    Common::SmallVector<const Element*, 16> path;
    for (auto* view = &anchor; view; view = view->parent_) {
        if (!view->IsPresented()) {
            return {};
        }
        path.push_back(view);
    }
    if (path.back() != root_.get()) {
        return {};
    }

    /*
     * Accumulate the same transforms as Paint. Recomputing each ancestor's full matrix
     * independently made placement quadratic in the depth of a scrolling document.
     */
    auto visible = SkRect::MakeSize(viewport_);
    auto matrix  = SkMatrix::I();
    for (auto it = path.rbegin(); it != path.rend(); ++it) {
        const auto& view   = **it;
        const auto  offset = view.parent_ ? view.parent_->GetChildOffset(view) : SkPoint{0, 0};
        if (view.HasTransform()) {
            matrix.preConcat(view.GetParentTransform(offset));
        } else {
            matrix.preTranslate(view.bounds_.left() + offset.x(), view.bounds_.top() + offset.y());
        }
        const auto rect =
            matrix.mapRect(SkRect::MakeWH(view.bounds_.width(), view.bounds_.height()));
        if (!rect.isFinite() || !visible.intersect(rect)) {
            return {};
        }
        if (nativeBounds && &view == &anchor && matrix.isScaleTranslate() &&
            matrix.getScaleX() > 0 && matrix.getScaleY() > 0) {
            *nativeBounds = rect;
        }
    }
    return visible;
}

/**
 * @brief Resolve an anchor against the owning viewport before screen placement.
 * @param popup Popup with the preferred size and visible owner.
 * @return Geometry in the owner's client area or no value if the owner moved out of view.
 */
std::optional<ToolPopupPlacement> ElementHost::GetToolPopupPlacement(
    const Detail::AnchoredPopupState& popup) const noexcept {
    const auto anchor = popup.anchor_.lock();
    auto       bounds = anchor ? GetVisibleAnchor(*anchor) : std::nullopt;
    if (!bounds) {
        return {};
    }
    if (popup.origin_) {
        const auto transform = GetTransformToWindow(*anchor);
        if (!transform) {
            return {};
        }
        const auto point = transform->mapPoint(*popup.origin_);
        auto requested   = SkRect::MakeXYWH(point.x(), std::max(0.f, point.y() - 1.f), 1.f, 1.f);
        if (!point.isFinite() || !requested.intersect(SkRect::MakeSize(viewport_))) {
            return {};
        }
        bounds = requested;
    }
    const auto width = popup.preferred_size_.width() == 0 ? anchor->bounds_.width()
                                                          : popup.preferred_size_.width();

    /*
     * Expanding both anchor edges keeps the same clearance if the backend flips placement.
     */
    bounds->outset(popup.beside_ ? popup.gap_ : 0, popup.beside_ ? 0 : popup.gap_);
    return ToolPopupPlacement{
        *bounds,
        SkSize::Make(width, popup.preferred_size_.height()),
        anchor->GetWritingDirection() == YGDirectionRTL,
        popup.beside_};
}

/**
 * @brief Place below the anchor when possible and flip above for greater space.
 * @param popup State receiving the viewport-clipped rectangle.
 * @return True when visible content can fit adjacent to the owner.
 */
bool ElementHost::PlacePopup(Detail::AnchoredPopupState& popup) const noexcept {
    const auto placement = GetToolPopupPlacement(popup);
    if (!placement) {
        return false;
    }
    const auto frame = Detail::PlaceToolPopup(
        placement->anchor_,
        placement->size_,
        SkRect::MakeSize(viewport_),
        placement->align_right_,
        placement->beside_);
    if (!frame) {
        return false;
    }
    popup.frame_ = *frame;
    return true;
}

/**
 * @brief Run the popup's own Yoga layout and Skia drawing above the main tree.
 * @param canvas Borrowed window canvas.
 * @param timestamp Animation time shared with the main tree.
 * @return True when the still-attached popup has pending animation.
 */
bool ElementHost::DrawPopup(SkCanvas& canvas, Window::Clock::time_point timestamp) {
    const auto popup = popup_;
    if (!popup) {
        return false;
    }
    const bool hasKeyboardFocus = window_->HasNativeKeyboardFocus();
    if ((popup->had_keyboard_focus_ && !hasKeyboardFocus) || window_->IsInputBlocked()) {
        ClosePopup();
        return false;
    }
    popup->had_keyboard_focus_ = hasKeyboardFocus;
    if (popup->native_host_) {
        const auto placement   = GetToolPopupPlacement(*popup);
        auto&      popupWindow = *popup->native_host_->window_;
        if (!placement || popupWindow.IsClosed() ||
            !popupWindow.PositionNativeToolPopup(*window_, *placement)) {
            ClosePopup();
        }
        return false;
    }
    if (!PlacePopup(*popup)) {
        ClosePopup();
        return false;
    }
    const auto anchor    = popup->anchor_.lock();
    const auto direction = anchor->GetWritingDirection();
    const auto available = SkSize::Make(popup->frame_.width(), popup->frame_.height());
    auto&      content   = *popup->content_;
    content.Layout(available, direction);
    if (popup != popup_) {
        return false;
    }
    const bool animate = content.AdvanceFrame(
        timestamp, window_->HasVSync(), window_->GetFrameDisplayTime().has_value());
    if (popup != popup_) {
        return false;
    }
    content.Layout(available, direction);
    if (popup != popup_) {
        return false;
    }
    popup->offset_.set(
        popup->frame_.left() - content.bounds_.left(), popup->frame_.top() - content.bounds_.top());
    SkAutoCanvasRestore restore(&canvas, true);
#if defined(_WIN32)
    if (window_->application_ && window_->application_->GetBackend() == BackendKind::WINDOWS) {
        const float scale   = window_->GetMetrics().scale_;
        auto        outline = content.GetPaintOutline(popup->frame_);
        if (outline.isRect()) {
            outline.setRectXY(popup->frame_, 10.f, 10.f);
        }
        Detail::PaintFrameShadow(canvas, outline, scale, 1.f / scale);
        canvas.clipRRect(outline, true);
        content.PaintAt(canvas, popup->offset_);
        Detail::PaintFrameEdge(canvas, outline, scale, 1.f / scale);
        return animate && popup == popup_;
    }
#endif
    canvas.clipRect(popup->frame_);
    content.PaintAt(canvas, popup->offset_);
    return animate && popup == popup_;
}

/**
 * @brief Pick the frontmost component without dispatching input or requesting layout.
 * @param position Logical point in this host's client area.
 * @return Retained deepest hit, including descendants of disabled containers.
 */
std::shared_ptr<Element> ElementHost::PickElement(SkPoint position) const {
    if (window_->IsClosed() || !ContainsClientPoint(position)) {
        return {};
    }
    auto* hit = HitWindow(position, nullptr, HitTestMode::INSPECTION);
    return hit ? hit->weak_from_this().lock() : nullptr;
}

/**
 * @brief Reject positions outside the laid-out client area.
 * @param point Logical window point.
 * @return True when the client's layout rectangle contains the point.
 */
bool ElementHost::ContainsClientPoint(SkPoint point) const noexcept {
    return point.isFinite() && SkRect::MakeSize(viewport_).contains(point.x(), point.y());
}

/**
 * @brief Locate a pointer target using the popup's paint transform first.
 * @param point Logical window position.
 * @param path Optional retained hit path.
 * @param mode Selection rule for candidate elements.
 * @return Deepest target of the topmost intersected tree.
 */
Element* ElementHost::HitWindow(SkPoint point, InputPath* path, HitTestMode mode) const {
    if (popup_ && !popup_->native_host_ && popup_->frame_.contains(point.x(), point.y())) {
        if (auto* hit = Hit(popup_->content_, point - popup_->offset_, path, mode)) {
            return hit;
        }
    }
    return Hit(root_, point, path, mode);
}

}
