/**
 * @file element-host.cc
 * @brief Drives Yoga and Skia and translates native input into local view events.
 */

#include "element-host.h"
#include "../model/bindings.h"
#include "include/core/SkCanvas.h"
#include "include/gpu/ganesh/GrDirectContext.h"

#if defined(XOS_UI_RICH_CLIPBOARD)
#include "clipboard/clipboard.h"
#include "../../backend/unicode.h"
#include "../controller/ext/rich-editor.h"
#endif

#include "anchored-popup-state.h"
#include "element-children.h"
#include "element-group.h"
#if !defined(XOS_UI_DISABLE_VIEW_LABEL)
#include "../controller/basic/label.h"
#endif
#include "../../backend/application.h"
#include "../../backend/key-event.h"
#include "../../backend/window-options.h"
#if !defined(XOS_UI_DISABLE_VIEW_WEB_VIEW)
#include "../controller/ext/web.h"
#endif
#include "common/container/inlined-vector.h"
#include "common/functional/scope-exit.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace XOS::UI {

/**
 * @brief Preserve context menus on controls above a surface accepting auxiliary drags.
 * @param position Logical client point.
 * @return True for a direct hit on an enabled opt-in element.
 */
bool ElementHost::CanStartAuxiliaryDrag(SkPoint position) const {
    if (popup_ || !captured_.expired() || !ContainsClientPoint(position)) {
        return false;
    }
    const auto* hit = HitWindow(position);
    return hit && hit->IsEnabled() && hit->auxiliary_drag_enabled_;
}

/**
 * @brief Keeps the usual eight-level route on the dispatch stack, including nested dispatch.
 */
class ElementHost::InputPath final : public Common::SmallVector<std::shared_ptr<Element>, 8> {};

namespace {

/**
 * @brief Event names used to route actions through the view tree.
 */
constexpr char kPointerMoveEvent[]   = "pointer-move";
constexpr char kPointerDownEvent[]   = "pointer-down";
constexpr char kPointerUpEvent[]     = "pointer-up";
constexpr char kPointerCancelEvent[] = "pointer-cancel";
constexpr char kScrollEvent[]        = "scroll";
constexpr char kContextMenuEvent[]   = "context-menu";
constexpr char kPointerEvent[]       = "pointer";
constexpr char kFileDropEvent[]      = "file-drop";
constexpr char kKeyCommandEvent[]    = "key-command";
constexpr char kTextInputEvent[]     = "text-input";
constexpr char kBlurEvent[]          = "blur";
constexpr char kFocusEvent[]         = "focus";

/**
 * @brief Text, formats and tokens used by this implementation.
 */
constexpr char kEmptyFileListJson[] = "[]";

/**
 * @brief Translate a pointer action to the event subscription vocabulary.
 * @param type Portable pointer action.
 * @return Case-sensitive public type name.
 */
std::string_view GetPointerType(PointerEvent::Type type) {
    switch (type) {
    case PointerEvent::Type::MOVE:         return kPointerMoveEvent;
    case PointerEvent::Type::DOWN:         return kPointerDownEvent;
    case PointerEvent::Type::UP:           return kPointerUpEvent;
    case PointerEvent::Type::CANCEL:       return kPointerCancelEvent;
    case PointerEvent::Type::SCROLL:       return kScrollEvent;
    case PointerEvent::Type::CONTEXT_MENU: return kContextMenuEvent;
    }
    return kPointerEvent;
}

}

/**
 * @brief Check whether the view can become a hosted root.
 * @param root Candidate view, or null.
 * @return True for an existing view with no parent or host.
 */
bool ElementHost::IsDetachedRoot(const Element* root) noexcept {
    return root && !root->parent_ && !root->host_;
}

/**
 * @brief Register a detached root with the native window.
 * @param window Shared window that will host the tree.
 * @param root Shared detached view.
 * @return Owned host, or null if either input is invalid.
 */
std::shared_ptr<ElementHost> ElementHost::Attach(
    std::shared_ptr<Window>  window,
    std::shared_ptr<Element> root) {
    if (!window || window->IsClosed() || window->HasClient() || !IsDetachedRoot(root.get())) {
        return {};
    }
    auto host = std::shared_ptr<ElementHost>(new ElementHost(std::move(window), std::move(root)));
    host->root_->SetHost(host.get());
    host->window_->SetClient(host);
    return host;
}

/**
 * @brief Open a native window and retain its view tree through native teardown.
 * @param app Application which owns the new window.
 * @param options Initial native window settings.
 * @param root Detached view tree to display.
 * @param onClosed Optional notification after native teardown and owner input restoration.
 * @return Shared scene, or null when the root or window is unavailable.
 */
std::shared_ptr<ElementHost> ElementHost::OpenWindow(
    Application&             app,
    const WindowOptions&     options,
    std::shared_ptr<Element> root,
    std::function<void()>    onClosed) {
    if (!IsDetachedRoot(root.get())) {
        return {};
    }
    const auto window = [&] {
        const auto role = root->GetWindowBackdrop();
        if (options.backdrop_ != WindowBackdrop::NONE || role == WindowBackdrop::NONE) {
            return app.OpenWindow(options);
        }
        auto configured      = options;
        configured.backdrop_ = role;
        return app.OpenWindow(configured);
    }();
    if (!window) {
        return {};
    }
    XOS::Common::ScopeExit closeOnFailure([&]() noexcept { window->Close(); });
    auto                   host = Attach(window, std::move(root));
    if (!host) {
        return {};
    }
    window->close_completion_ = [scene = host, notify = std::move(onClosed)]() mutable {
        scene.reset();
        if (notify) {
            notify();
        }
    };
    closeOnFailure.Release();
    return host;
}

/**
 * @brief Get the native window attached to this scene.
 * @return Shared window, which may already be closed.
 */
std::shared_ptr<Window> ElementHost::GetWindow() const noexcept {
    return window_;
}

/**
 * @brief Get the scene's current root element.
 * @return Shared root element.
 */
std::shared_ptr<Element> ElementHost::GetRoot() const noexcept {
    return root_;
}

/**
 * @brief Retain the live theme session alongside the built scene.
 * @param theme Shared session already used by the layout builder.
 */
void ElementHost::SetThemeSession(std::shared_ptr<ThemeSession> theme) noexcept {
    theme_session_ = std::move(theme);
}

/**
 * @brief Access the scene's runtime palette and package selection.
 * @return Shared theme session, or null.
 */
std::shared_ptr<ThemeSession> ElementHost::GetThemeSession() const noexcept {
    return theme_session_;
}

/**
 * @brief Look up an ID against the current root and its descendants.
 * @param id Case-sensitive element ID without the XML prefix.
 * @return Shared element, or null if the ID is missing.
 */
std::shared_ptr<Element> ElementHost::Find(std::string_view id) const {
    if (id.empty()) {
        return {};
    }
    if (root_->GetId() == id) {
        return root_;
    }
    const auto* group = dynamic_cast<const ElementGroup*>(root_.get());
    return group ? group->FindViewById(id) : nullptr;
}

/**
 * @brief Retain the window and root for native drawing.
 * @param window Target window.
 * @param root Element tree root.
 */
ElementHost::ElementHost(std::shared_ptr<Window> window, std::shared_ptr<Element> root)
    : window_(std::move(window)), root_(std::move(root)) {
}

/**
 * @brief Detach the root and invalidate the native drawable.
 */
ElementHost::~ElementHost() {
    UpdateHoverState(nullptr);
    if (const auto focused = focused_.lock()) {
        focused->SetInteractionFocused(false);
        focused->MarkPaintDirty();
    }
    OnWindowClosing();
    root_->SetHost(nullptr);
    if (popup_) {
        if (popup_->native_host_) {
            popup_->native_host_->window_->Close();
        } else {
            popup_->content_->SetHost(nullptr);
        }
        popup_.reset();
    }
    window_->UpdateTextInput();
    Invalidate();
}

#if !defined(XOS_UI_DISABLE_VIEW_WEB_VIEW)
/**
 * @brief Track this element so hidden or detached browsers can be retired as well.
 * @param browser Attached browser element.
 */
void ElementHost::TrackWebView(const std::shared_ptr<WebView>& browser) {
    if (window_->IsClosed()) {
        browser->Detach(*this);
        return;
    }
    if (std::ranges::none_of(
            web_views_, [&](const auto& entry) { return entry.lock() == browser; })) {
        web_views_.push_back(browser);
        Invalidate();
    }
}

/**
 * @brief Update browser placement independently of paint damage and tile reuse.
 * @param canvas Bound window destination used to prepare imported page images.
 * @param scale Physical pixels per logical pixel.
 */
void ElementHost::SynchronizeWebViews(SkCanvas& canvas, float scale) {
    if (web_views_.empty() || window_->IsClosed()) {
        return;
    }

    /*
     * A native callback can close or reparent another browser during synchronization.
     */
    const Common::SmallVector<std::weak_ptr<WebView>, 4> active(
        web_views_.begin(), web_views_.end());
    for (const auto& entry : active) {
        const auto view = entry.lock();
        if (!view || view->registered_host_ != this) {
            continue;
        }
        if (view->GetHost() != this) {
            view->Detach(*this);
            continue;
        }
        auto       bounds = SkRect::MakeEmpty();
        const auto clip   = GetVisibleAnchor(*view, &bounds);
        view->Synchronize(*window_, canvas, bounds, clip.value_or(SkRect::MakeEmpty()), scale);
    }
    std::erase_if(web_views_, [&](const auto& entry) {
        const auto view = entry.lock();
        return !view || view->registered_host_ != this;
    });
}
#endif

/**
 * @brief Release backing storage held by this view during a cache purge.
 */
void ElementHost::OnReleaseTileCaches() noexcept {
    if (const auto root = root_) {
        root->ReleaseTileCaches();
    }
    if (popup_ && !popup_->native_host_) {
        popup_->content_->ReleaseTileCaches();
    }
}

/**
 * @brief Retire scroll motion and native browser children before the native parent is destroyed.
 */
void ElementHost::OnWindowClosing() noexcept {
    CancelScroll();
    if (root_) {
        root_->StopAnimationTree(true);
    }
    if (popup_ && !popup_->native_host_) {
        popup_->content_->StopAnimationTree(true);
    }
#if !defined(XOS_UI_DISABLE_VIEW_WEB_VIEW)
    for (const auto& entry : std::exchange(web_views_, {})) {
        if (const auto view = entry.lock()) {
            view->Detach(*this);
        }
    }
#endif
}

/**
 * @brief Apply to subsequent tooltip activations. Zero shows on the next paint.
 * @param delay Delay for tooltip delay.
 */
void ElementHost::SetTooltipDelay(std::chrono::milliseconds delay) noexcept {
    tooltip_delay_ =
        std::clamp(delay, std::chrono::milliseconds::zero(), std::chrono::milliseconds(60000));
}

/**
 * @brief Cancel the pending tooltip and dismiss its visible surface.
 */
void ElementHost::ClearTooltip() noexcept {
    if (tooltip_due_ == Window::Clock::time_point{}) {
        return;
    }
    tooltip_anchor_.reset();
    tooltip_due_ = {};
    if (std::exchange(tooltip_visible_, false)) {
        Invalidate();
    }
}

/**
 * @brief Schedule tooltip display for the current hover target.
 * @param target Destination of the operation.
 * @param keyboard Whether navigation originated from the keyboard.
 */
void ElementHost::ArmTooltip(Element* target, bool keyboard) {
#if !defined(XOS_UI_DISABLE_VIEW_LABEL)
    while (target && target->GetTooltip().empty()) {
        target = target->parent_;
    }
    if (!target || popup_ || !HasActiveWindow()) {
        return ClearTooltip();
    }
    if (tooltip_anchor_.lock().get() == target && keyboard == tooltip_keyboard_) {
        return;
    }
    ClearTooltip();
    tooltip_anchor_   = target->weak_from_this();
    tooltip_keyboard_ = keyboard;
    tooltip_due_      = Window::Clock::now() + tooltip_delay_;
    if (tooltip_delay_.count()) {
        InvalidateAt(tooltip_due_);
    } else {
        Invalidate();
    }
#endif
}

/**
 * @brief Paint above the scene without changing its layout, event path or active popup.
 * @param canvas Canvas borrowed for the drawing operation.
 */
void ElementHost::DrawTooltip(SkCanvas& canvas) {
#if !defined(XOS_UI_DISABLE_VIEW_LABEL)
    const auto anchor = tooltip_anchor_.lock();
    if (!anchor || popup_ || !HasActiveWindow() || anchor->GetTooltip().empty()) {
        return ClearTooltip();
    }
    if (Window::Clock::now() < tooltip_due_) {
        return InvalidateAt(tooltip_due_);
    }
    auto bounds = GetAccessibilityBounds(*anchor);
    if (!bounds.intersect(SkRect::MakeSize(viewport_)) || viewport_.width() < 48 ||
        viewport_.height() < 42) {
        return ClearTooltip();
    }
    if (!tooltip_keyboard_) {
        if (!pointer_position_ ||
            !bounds.contains(pointer_position_->x(), pointer_position_->y())) {
            return ClearTooltip();
        }
        auto* hit = HitWindow(*pointer_position_);
        while (hit && hit != anchor.get()) {
            hit = hit->parent_;
        }
        if (!hit) {
            return ClearTooltip();
        }
    }

    /**
     * @brief Lightweight text overlay positioned and dismissed by the element host.
     */
    struct Hint final : Label {
        /**
         * @brief Viewport used by the element host.
         */
        SkSize viewport_{};

        /**
         * @brief Size used by the element host.
         */
        SkSize size_{};

        /**
         * @brief Direction used by the element host.
         */
        YGDirection direction_ = YGDirectionInherit;
    };

    if (!tooltip_label_) {
        auto label = std::make_shared<Hint>();
        label->SetFontSize(12);
        label->SetTextColor(SK_ColorWHITE);
        label->SetBackground(0xFA242426);
        label->SetPhysicalBorder(1, 0x48FFFFFF);
        label->SetCornerRadius(7);
        label->SetShadow({0, 3}, 5, 0x38000000);
        label->SetAttribute("padding-horizontal", "10");
        label->SetAttribute("padding-vertical", "6");
        label->SetAttribute("wrap", "true");
        label->SetAttribute("clip-to-outline", "true");
        tooltip_label_ = std::move(label);
    }
    auto& label = static_cast<Hint&>(*tooltip_label_);
    if (label.GetText() != anchor->GetTooltip() || label.viewport_ != viewport_ ||
        label.direction_ != anchor->GetWritingDirection()) {
        label.SetText(anchor->GetTooltip());
        label.viewport_   = viewport_;
        label.direction_  = anchor->GetWritingDirection();
        const float limit = std::min(320.f, viewport_.width() - 16);
        const auto  text  = tooltip_label_->MeasureContentForWidth(limit - 22);
        label.size_       = SkSize::Make(
            std::min(limit, text.width() + 22),
            std::min(viewport_.height() - 16, text.height() + 14));
        label.Layout(label.size_, label.direction_);
    }
    const auto size = label.size_;
    const auto x =
        std::clamp(bounds.centerX() - size.width() / 2, 8.f, viewport_.width() - size.width() - 8);
    const auto bottom = viewport_.height() - size.height() - 8;
    const auto y =
        bounds.bottom() + 7 <= bottom ? bounds.bottom() + 7 : bounds.top() - size.height() - 7;
    SkAutoCanvasRestore save(&canvas, true);
    canvas.translate(
        std::round(x * layout_scale_.width()) / layout_scale_.width(),
        std::round(std::clamp(y, 8.f, bottom) * layout_scale_.height()) / layout_scale_.height());
    label.Paint(canvas);
    tooltip_visible_ = true;
#endif
}

/**
 * @brief Queue a coalesced redraw through the platform contract.
 */
void ElementHost::Invalidate() noexcept {
    if (preparing_frame_) {
        preparation_invalidated_ = true;
        return;
    }
    window_->RequestFrame();
}

/**
 * @brief Forward a deferred invalidation to the native frame scheduler.
 * @param due Earliest monotonic time for the update.
 */
void ElementHost::InvalidateAt(Window::Clock::time_point due) noexcept {
    window_->RequestFrameAt(due);
}

/**
 * @brief Combine logical view focus with the window's keyboard and modal state.
 * @param view Candidate for keyboard input.
 * @return True if the candidate can receive keyboard input.
 */
bool ElementHost::HasActiveKeyboardFocus(const Element& view) const noexcept {
    return focused_.lock().get() == &view && HasActiveWindow();
}

/**
 * @brief Check the window's keyboard activation and modal policy.
 * @return True when scene focus is also active at the desktop level.
 */
bool ElementHost::HasActiveWindow() const noexcept {
    return window_->HasNativeKeyboardFocus() && !window_->IsClosed() && !window_->IsInputBlocked();
}

/**
 * @brief Invalidate the focused branch's paint, including any enclosing tile recordings.
 */
void ElementHost::OnWindowKeyboardActivityChanged() noexcept {
    if (!HasActiveWindow()) {
        ClearTooltip();
    }
    if (const auto cancel = shortcut_cancel_; cancel && !HasActiveWindow()) {
        try {
            (*cancel)();
        } catch (...) {
            /*
             * Native keyboard focus notification cannot propagate application exceptions.
             */
        }
    }
    if (const auto focused = focused_.lock()) {
        focused->MarkPaintDirty();
    }
}

/**
 * @brief Check whether focus changes affect the active scene.
 * @return True for focused controls, popups that close on blur or hosted browsers.
 */
bool ElementHost::NeedsPaintOnKeyboardFocusChange() const noexcept {
    return !focused_.expired() || popup_ || tooltip_visible_ || !web_views_.empty();
}

/**
 * @brief Moving a plain scene keeps the same pixels in client coordinates.
 * @return True if the operation succeeds.
 */
bool ElementHost::NeedsPaintOnWindowMove() const noexcept {
    return popup_ || !web_views_.empty() || !focused_.expired();
}

/**
 * @brief Start or stop sampling work within each completed host draw.
 * @param enabled True to collect new samples.
 */
void ElementHost::SetDrawTimingEnabled(bool enabled) noexcept {
    if (enabled) {
        draw_timing_.emplace();
    } else {
        draw_timing_.reset();
    }
}

/**
 * @brief Return a complete draw sample while timing is active.
 * @return Recent timing, or null when none has completed.
 */
const ElementDrawTiming* ElementHost::GetLastDrawTiming() const noexcept {
    return draw_timing_ && draw_timing_->ended_ != Window::Clock::time_point{} ? &*draw_timing_
                                                                               : nullptr;
}

/**
 * @brief Size the root in logical pixels and run the Skia paint traversal.
 * @param canvas Borrowed logical canvas.
 * @param metrics Current physical size and scale.
 */
void ElementHost::Draw(SkCanvas& canvas, WindowMetrics metrics) {
    std::optional<ElementDrawTiming> timing;
    Window::Clock::time_point        checkpoint;
    if (draw_timing_) {
        checkpoint                = Window::Clock::now();
        timing.emplace().started_ = checkpoint;
    }
    const Detail::DrawObserverScope observe(timing ? &*timing : nullptr);
    const auto record = [&](Window::Clock::duration ElementDrawTiming::* stage) {
        if (timing) {
            const auto now = Window::Clock::now();
            (*timing).*stage += now - std::exchange(checkpoint, now);
        }
    };
    auto       root     = root_;
    const auto viewport = SkSize::Make(metrics.GetLogicalWidth(), metrics.GetLogicalHeight());
    const auto scale    = SkSize::Make(metrics.GetPixelScaleX(), metrics.GetPixelScaleY());
    if (layout_scale_ != scale) {
        layout_scale_ = scale;

        /*
         * Native screen-space bounds change even when the logical viewport is identical.
         */
        InvalidateAccessibilityTree();
        if (!tooltip_keyboard_) {
            ClearTooltip();
        }

        /*
         * Moving to another display can leave the logical viewport unchanged.
         */
        root->available_.reset();
        if (popup_ && !popup_->native_host_) {
            popup_->content_->available_.reset();
        }
    }
    viewport_ = viewport;
    Window::Clock::time_point timestamp;
    bool                      animate = false;
    {
        /*
         * Layout can invalidate while binding virtual rows. Paint those changes in this frame
         * and request another only when preparation could not finish the same root.
         */
        bool prepared    = false;
        preparing_frame_ = true;
        const XOS::Common::ScopeExit finishPreparation([&]() noexcept {
            preparing_frame_ = false;
            if (std::exchange(preparation_invalidated_, false) &&
                (!prepared || root->NeedsLayout(viewport, root_direction_))) {
                window_->RequestFrame();
            }
        });
        root->Layout(viewport, root_direction_);
        record(&ElementDrawTiming::layout_);
        if (root != root_) {
            return;
        }
        const auto tick  = window_->GetFrameDisplayTime();
        const bool paced = window_->HasVSync();
        timestamp = frame_clock_.Sample(tick, Window::Clock::now(), paced, metrics.refresh_hz_);
        animate   = root->AdvanceFrame(timestamp, paced, tick.has_value());
        record(&ElementDrawTiming::frame_update_);
        if (root != root_) {
            return;
        }
        root->Layout(viewport, root_direction_);
        if (root != root_) {
            return;
        }
        prepared = true;
    }
    record(&ElementDrawTiming::layout_);
#if !defined(XOS_UI_DISABLE_VIEW_WEB_VIEW)
    SynchronizeWebViews(canvas, metrics.scale_);
#endif
    record(&ElementDrawTiming::native_children_);
    if (root != root_ || window_->IsClosed()) {
        return;
    }
    root->Paint(canvas);
    if (root != root_) {
        return;
    }
    const bool animatePopup = DrawPopup(canvas, timestamp);
    if (tooltip_due_ != Window::Clock::time_point{}) {
        DrawTooltip(canvas);
    }
    record(&ElementDrawTiming::paint_);
    UpdatePointerCursor();
    if (auto focused = focused_.lock()) {
        if (!focused->CanReceiveFocus() || !GetTransformToWindow(*focused)) {
            SetFocus({});
        } else {
            window_->UpdateTextInput();
        }
    }
    if (animate || animatePopup) {
        /*
         * A native tick is required to continue playback. The next draw advances the scene.
         */
        static_cast<void>(window_->RequestAnimationFrame());
    }
    if (timing && draw_timing_) {
        record(&ElementDrawTiming::finish_);
        timing->ended_ = checkpoint;
        if (auto* context = GrAsDirectContext(canvas.recordingContext())) {
            int         count = 0;
            std::size_t bytes = 0;
            context->getResourceCacheUsage(&count, &bytes);
            timing->gpu_cache_bytes_ = bytes;
        }
        draw_timing_ = *timing;
    }
}

/**
 * @brief Dispatch captured gestures and bubble ordinary events through the hit path.
 * @param event Logical pointer event from the native window.
 */
void ElementHost::OnPointer(PointerEvent event) {
    if (event.type_ != PointerEvent::Type::MOVE) {
        ClearTooltip();
    }
    if (event.type_ == PointerEvent::Type::CONTEXT_MENU) {
        DispatchContextMenu(event);
        return;
    }
    using Source            = PointerEvent::ScrollSource;
    using Phase             = PointerEvent::ScrollPhase;
    const bool scroll       = event.type_ == PointerEvent::Type::SCROLL;
    const bool finger       = scroll && event.scroll_source_ == Source::FINGER;
    const bool native       = scroll && event.scroll_phase_ != Phase::NONE;
    const bool momentum     = native && event.scroll_source_ == Source::MOMENTUM;
    const bool contactStart = native && !momentum && event.scroll_phase_ == Phase::BEGAN;
    if (event.type_ == PointerEvent::Type::CANCEL || event.type_ == PointerEvent::Type::DOWN ||
        (finger && event.scroll_begin_) || contactStart) {
        CancelScroll();
    }
    if (contactStart) {
        scroll_sequence_ = ScrollSequence::NATIVE;
    }
    if (scroll && event.scroll_source_ == Source::FINGER_END) {
        /*
         * Moving the pointer or updating the visible rows cannot transfer a release to a new view.
         */
        const auto target = scroll_target_.lock();
        if (scroll_sequence_ != ScrollSequence::FINGER || !target || !target->IsEnabled() ||
            window_->IsInputBlocked() || window_->IsClosed()) {
            return;
        }
        const auto transform = GetTransformToWindow(*target);
        if (const auto inverse = transform ? transform->invert() : std::nullopt) {
            const auto point = inverse->mapPoint(SkPoint::Make(event.x_, event.y_));
            if (point.isFinite()) {
                event.x_ = point.x();
                event.y_ = point.y();
                static_cast<void>(target->DispatchPointer(event));
                return;
            }
        }
        CancelScroll();
        return;
    }
    if (scroll && !native && scroll_sequence_ == ScrollSequence::NATIVE) {
        CancelScroll();
    }
    if (native && scroll_sequence_ != ScrollSequence::NATIVE) {
        /*
         * Late native events cannot revive a cancelled or detached gesture.
         */
        return;
    }
    if (native && event.scroll_phase_ == Phase::CANCELLED) {
        CancelScroll();
        return;
    }
    const auto             scrollRevision = scroll_revision_;
    XOS::Common::ScopeExit finishMomentum([&]() noexcept {
        if (momentum && event.scroll_phase_ == Phase::ENDED && scrollRevision == scroll_revision_) {
            /*
             * Reject late packets while retaining the receiver until its final delta can paint.
             */
            scroll_sequence_ = ScrollSequence::NONE;
            ++scroll_revision_;
        }
    });
    if (native && event.scroll_x_ == 0 && event.scroll_y_ == 0) {
        return;
    }
    if (event.UpdatesPointerPosition()) {
        pointer_position_ = SkPoint::Make(event.x_, event.y_);
    }
    if (event.type_ == PointerEvent::Type::UP && std::exchange(discard_pointer_release_, false)) {
        return;
    }
    if (event.type_ == PointerEvent::Type::DOWN) {
        RetirePointerInput();
        discard_pointer_release_ = false;
    } else if (event.type_ == PointerEvent::Type::CANCEL) {
        for (auto* dispatch = active_input_; dispatch; dispatch = dispatch->previous_) {
            dispatch->retired_ = true;
        }
        discard_pointer_release_ = true;
        ClosePopup();
    }
    auto capture = captured_.lock();
    if (capture && (!capture->IsEnabled() || !GetTransformToWindow(*capture))) {
        RetirePointerInput(capture.get());
        capture.reset();
    }
    const bool useCapture = capture && event.type_ != PointerEvent::Type::DOWN &&
                            event.type_ != PointerEvent::Type::SCROLL;
    const bool             release = useCapture && (event.type_ == PointerEvent::Type::UP ||
                                        event.type_ == PointerEvent::Type::CANCEL);
    XOS::Common::ScopeExit refreshCursor([&]() noexcept {
        if (release) {
            UpdatePointerCursor();
        }
    });
    InputPath              path;
    if (useCapture) {
        if (!release) {
            UpdatePointerCursor();
        }
        path.push_back(capture);
    } else if (momentum) {
        const auto target = scroll_target_.lock();
        if (!target || !target->IsEnabled() || !GetTransformToWindow(*target)) {
            CancelScroll();
            return;
        }

        /*
         * Use the receiver's current ancestry for DOM capture and bubble without hit-testing
         * the latest cursor position. Recycled rows cannot move the gesture to another list.
         */
        for (auto* view = target.get(); view; view = view->parent_) {
            path.push_back(view->shared_from_this());
        }
        std::ranges::reverse(path);
    } else {
        if (event.type_ == PointerEvent::Type::CANCEL) {
            return;
        }
        auto* target = HitWindow(SkPoint::Make(event.x_, event.y_), &path);
        if (popup_ && event.type_ == PointerEvent::Type::DOWN &&
            (path.empty() || path.front() != popup_->content_)) {
            discard_pointer_release_ = true;
            ClosePopup();
            UpdatePointerCursor();
            return;
        }
        if (event.UpdatesPointerPosition()) {
            UpdatePointerCursor(target);
        }
        if (event.type_ == PointerEvent::Type::MOVE) {
            ArmTooltip(target, false);
        }
        if (path.empty()) {
            return;
        }
        if (!path.back()->IsEnabled()) {
            if (event.type_ != PointerEvent::Type::SCROLL) {
                return;
            }
            while (!path.empty() && !path.back()->IsEnabled()) {
                path.pop_back();
            }
            if (path.empty()) {
                return;
            }
        }
    }

    const auto    inputPopup   = popup_;
    const auto    focusSession = focus_session_;
    InputDispatch dispatch{path, active_input_};
    active_input_ = &dispatch;
    XOS::Common::ScopeExit restore([&]() noexcept {
        active_input_ = dispatch.previous_;
        if (dispatch.retired_ && event.type_ == PointerEvent::Type::DOWN && captured_.expired()) {
            discard_pointer_release_ = true;
        }
    });
    const auto             canAct = [&] {
        return !dispatch.retired_ && !window_->IsInputBlocked() && !window_->IsClosed() &&
               path.back()->IsEnabled();
    };
    ViewEvent routed(GetPointerType(event.type_), *path.back(), event);
    DispatchEvent(
        routed, this, useCapture ? std::span<const std::shared_ptr<Element>>{} : std::span(path));
    if (dispatch.retired_) {
        return;
    }
    if (event.type_ == PointerEvent::Type::UP || event.type_ == PointerEvent::Type::CANCEL) {
        if (capture) {
            capture->SetPointerPressed(false);
        }
        captured_.reset();
    }
    if (event.type_ != PointerEvent::Type::CANCEL && !canAct()) {
        return;
    }
    if (scroll && scrollRevision != scroll_revision_) {
        return;
    }
    if (routed.IsDefaultPrevented() && event.type_ != PointerEvent::Type::CANCEL) {
        if (capture && event.type_ == PointerEvent::Type::UP) {
            capture->DispatchPointer({PointerEvent::Type::CANCEL});
        }
        return;
    }

    if (event.type_ == PointerEvent::Type::DOWN && focusSession == focus_session_) {
        std::shared_ptr<Element> focus;
        for (auto it = path.rbegin(); it != path.rend(); ++it) {
            if (GetTransformToWindow(**it)) {
                if (auto* candidate = (*it)->GetPointerFocusTarget();
                    candidate && (*it)->focusable_ != false && candidate->CanReceiveFocus() &&
                    GetTransformToWindow(*candidate)) {
                    focus = candidate->weak_from_this().lock();
                    break;
                }
            }
        }
        if (focus || !inputPopup || path.front() != inputPopup->content_) {
            SetFocus(std::move(focus), true);
        }
        if (!canAct()) {
            return;
        }
    }
    bool dragPolicyResolved = false;
    for (auto iterator = path.rbegin(); iterator != path.rend(); ++iterator) {
        const auto& view = *iterator;
        if (momentum && iterator != path.rbegin()) {
            break;
        }
        if (event.type_ != PointerEvent::Type::CANCEL && !view->IsEnabled()) {
            continue;
        }
        const auto transform = GetTransformToWindow(*view);
        if (const auto inverse = transform ? transform->invert() : std::nullopt) {
            const auto point = inverse->mapPoint(SkPoint::Make(event.x_, event.y_));
            if (!point.isFinite()) {
                continue;
            }
            auto local = event;
            local.x_   = point.x();
            local.y_   = point.y();
            if (useCapture && event.type_ == PointerEvent::Type::MOVE) {
                view->SetPointerPressed(view->ContainsLocalPoint(point));
            }
            const bool handled = view->DispatchPointer(local);
            if (handled) {
                if (scroll && !momentum) {
                    if (scrollRevision == scroll_revision_ && view->IsEnabled() &&
                        GetTransformToWindow(*view)) {
                        scroll_target_   = view;
                        scroll_sequence_ = native   ? ScrollSequence::NATIVE
                                           : finger ? ScrollSequence::FINGER
                                                    : ScrollSequence::DIRECT;
                    } else {
                        view->OnScrollCancelled();
                    }
                }
                if (event.type_ == PointerEvent::Type::DOWN) {
                    if (canAct() && GetTransformToWindow(*view)) {
                        captured_ = view;
                        view->SetPointerPressed(true);
                        UpdatePointerCursor();
                    } else if (captured_.lock() != view) {
                        view->DispatchPointer({PointerEvent::Type::CANCEL});
                    }
                }
                break;
            }
            if (event.type_ != PointerEvent::Type::CANCEL && !canAct()) {
                break;
            }
            if (event.type_ == PointerEvent::Type::DOWN && !dragPolicyResolved &&
                view->window_drag_.has_value()) {
                dragPolicyResolved = true;
                if (*view->window_drag_ && GetTransformToWindow(*view) && window_->BeginMove()) {
                    break;
                }
            }
        }
    }
}

/**
 * @brief Query the active tree and popup without running a drag-time application callback.
 * @param position Logical client position.
 * @return True when there is an opted-in drop target with a listener.
 */
bool ElementHost::CanDropFiles(SkPoint position) const {
    return FindFileDropTarget(position) != nullptr;
}

/**
 * @brief Locate an opted-in component on the current topmost input path.
 * @param point Logical window position.
 * @return Borrowed target retaining normal modal, popup, clipping and z-order rules.
 */
Element* ElementHost::FindFileDropTarget(SkPoint point) const {
    if (!point.isFinite()) {
        return nullptr;
    }
    for (auto* candidate = HitWindow(point); candidate; candidate = candidate->parent_) {
        if (candidate->IsEnabled() && candidate->AcceptsFileDrop() &&
            candidate->HasEventSubscriber(kFileDropEvent)) {
            return candidate;
        }
    }
    return nullptr;
}

/**
 * @brief Deliver file paths once through the ordinary DOM dispatch route.
 * @param event Entire drop data, moved into the event payload.
 * @return True if an eligible target received delivery without preventing acceptance.
 */
bool ElementHost::OnFileDrop(FileDropEvent event) {
    auto* target = FindFileDropTarget(event.position_);
    if (!target || event.paths_.empty()) {
        return false;
    }
    const auto point = event.position_;
    ViewEvent  routed(kFileDropEvent, *target, std::move(event));
    routed.window_pointer_ = point;
    DispatchEvent(routed);
    return !routed.IsDefaultPrevented();
}

/**
 * @brief Give capture, target and bubble listeners priority over the default context menu.
 * @param event Pointer position in the window hosting the target tree.
 */
void ElementHost::DispatchContextMenu(PointerEvent event) {
    InputPath  path;
    const auto point = SkPoint::Make(event.x_, event.y_);
    if (!point.isFinite() || !HitWindow(point, &path) || !path.back()->IsEnabled()) {
        return;
    }
    InputDispatch dispatch{path, active_input_};
    active_input_ = &dispatch;
    XOS::Common::ScopeExit restore([&]() noexcept { active_input_ = dispatch.previous_; });
    ViewEvent              routed(GetPointerType(event.type_), *path.back(), event);
    DispatchEvent(routed, this, path);
    if (routed.IsDefaultPrevented() || window_->IsClosed() || window_->IsInputBlocked()) {
        return;
    }
    for (auto it = path.rbegin(); it != path.rend(); ++it) {
        if (dispatch.retired_ || window_->IsClosed() || window_->IsInputBlocked()) {
            return;
        }
        const auto& element   = *it;
        const auto  transform = GetTransformToWindow(*element);
        if (!element->IsEnabled() || !transform) {
            continue;
        }
        if (const auto inverse = transform->invert();
            inverse && element->OnContextMenu(inverse->mapPoint(point))) {
            return;
        }
    }
}

/**
 * @brief Stop recomputing cursor styles after a native leave event.
 */
void ElementHost::OnPointerLeave() {
    if (!tooltip_keyboard_) {
        ClearTooltip();
    }
    pointer_position_.reset();
    UpdateHoverState(nullptr);
}

/**
 * @brief Re-hit-test the current pointer after layout or declarative style changes.
 */
void ElementHost::UpdatePointerCursor() {
    if (pointer_position_ && !window_->IsClosed() && !window_->IsInputBlocked()) {
        UpdatePointerCursor(HitWindow(*pointer_position_));
    }
}

/**
 * @brief Resolve the cursor with deepest view precedence and native control defaults.
 * @param target Deepest visible view or null for the system arrow.
 */
void ElementHost::UpdatePointerCursor(Element* target) {
    if (window_->IsInputBlocked()) {
        UpdateHoverState(nullptr);
        return;
    }
    UpdateHoverState(target);

    const auto localDefault = [&](const Element& view, bool captured) {
        const auto fallback = captured ? CursorKind::AUTO : view.GetDefaultCursorKind();
        if (pointer_position_ && (captured || fallback != CursorKind::AUTO)) {
            const auto transform = GetTransformToWindow(view);
            if (const auto inverse = transform ? transform->invert() : std::nullopt) {
                const auto point = inverse->mapPoint(*pointer_position_);
                if (point.isFinite()) {
                    return view.GetDefaultCursorKindAt(point, captured);
                }
            }
        }
        return fallback;
    };
    const auto apply = [&](const Element& view, bool captured) {
        if (!view.IsEnabled() || (view.cursor_ && view.cursor_->shape_ == CursorKind::INHERIT)) {
            return false;
        }

        /*
         * An explicit closed hand or hidden pointer belongs to the drag, including when
         * it crosses another control with its own hover cursor.
         */
        if (captured && view.cursor_ &&
            (view.cursor_->shape_ == CursorKind::GRABBING ||
             view.cursor_->shape_ == CursorKind::NONE)) {
            window_->SetCursor(*view.cursor_);
            return true;
        }
        const auto preferred = captured || !view.cursor_ || view.cursor_->shape_ == CursorKind::AUTO
                                   ? localDefault(view, captured)
                                   : CursorKind::AUTO;
        if (preferred == CursorKind::AUTO && (captured || !view.cursor_)) {
            return false;
        }
        auto cursor = view.cursor_.value_or(Cursor{});
        if (cursor.shape_ == CursorKind::AUTO) {
            cursor.shape_ = preferred == CursorKind::AUTO ? CursorKind::ARROW : preferred;
        }
        window_->SetCursor(cursor);
        return true;
    };

    if (const auto capture = captured_.lock(); capture && apply(*capture, true)) {
        return;
    }
    for (auto* current = target; current; current = current->parent_) {
        if (apply(*current, false)) {
            return;
        }
    }
    window_->SetCursor(Cursor{.shape_ = CursorKind::ARROW});
}

/**
 * @brief Invalidate only the stateful elements entering or leaving the hovered branch.
 * @param target Frontmost hit, or null outside the client area.
 */
void ElementHost::UpdateHoverState(Element* target) {
    while (target && !target->IsEnabled()) {
        target = target->parent_;
    }
    auto*       current = target;
    std::size_t matched = 0;
    for (const auto& previous : hovered_path_) {
        const auto element = previous.lock();
        if (!element || element.get() != current) {
            break;
        }
        current = current->parent_;
        ++matched;
    }
    if (!current && matched == hovered_path_.size()) {
        return;
    }
    for (const auto& previous : hovered_path_) {
        if (const auto element = previous.lock()) {
            auto* ancestor = target;
            while (ancestor && ancestor != element.get()) {
                ancestor = ancestor->parent_;
            }
            if (!ancestor) {
                element->SetHovered(false);
            }
        }
    }
    hovered_path_.clear();
    for (auto* element = target; element; element = element->parent_) {
        hovered_path_.push_back(element->weak_from_this());
        element->SetHovered(true);
    }
}

/**
 * @brief Retire the matching receiver before changing the active input path.
 * @param subtree Limit cancellation to this branch, or null for the whole host.
 */
void ElementHost::CancelScroll(const Element* subtree) noexcept {
    const auto target = scroll_target_.lock();
    if (subtree) {
        auto* view = target.get();
        while (view && view != subtree) {
            view = view->parent_;
        }
        if (!view) {
            return;
        }
    }
    scroll_target_.reset();
    scroll_sequence_ = ScrollSequence::NONE;
    ++scroll_revision_;
    if (target) {
        target->OnScrollCancelled();
    }
}

/**
 * @brief Invalidate in-flight defaults before notifying a retired capture.
 * @param subtree Branch that lost input eligibility, or null for a whole-window change.
 */
void ElementHost::RetirePointerInput(const Element* subtree) {
    const auto affected = [subtree](const Element* view) {
        for (; view; view = view->parent_) {
            if (!subtree || view == subtree) {
                return true;
            }
        }
        return false;
    };
    for (auto* dispatch = active_input_; dispatch; dispatch = dispatch->previous_) {
        if (affected(dispatch->path_.back().get()) ||
            (subtree &&
             std::ranges::find(dispatch->path_, subtree, &std::shared_ptr<Element>::get) !=
                 dispatch->path_.end())) {
            dispatch->retired_ = true;
        }
    }
    if (auto capture = captured_.lock(); affected(capture.get())) {
        captured_.reset();
        capture->SetPointerPressed(false);
        discard_pointer_release_ = true;
        capture->DispatchPointer({PointerEvent::Type::CANCEL});
    }
}

/**
 * @brief Retire gestures that still refer to an input branch being removed.
 * @param subtree Former input branch, with its descendants still linked.
 */
void ElementHost::RetireSubtreeInput(const Element& subtree) {
    if (const auto anchor = tooltip_anchor_.lock()) {
        for (auto* p = anchor.get(); p; p = p->parent_) {
            if (p == &subtree) {
                ClearTooltip();
                break;
            }
        }
    }
    CancelScroll(&subtree);
    RetirePointerInput(&subtree);
}

/**
 * @brief Cancel input from a disabled branch while allowing callbacks to replace the tree.
 */
void ElementHost::RetireDisabledInput() {
    for (auto* dispatch = active_input_; dispatch; dispatch = dispatch->previous_) {
        if (!dispatch->path_.back()->IsEnabled()) {
            dispatch->retired_ = true;
        }
    }
    if (const auto scroll = scroll_target_.lock(); scroll && !scroll->IsEnabled()) {
        CancelScroll();
    }
    if (const auto capture = captured_.lock(); capture && !capture->IsEnabled()) {
        RetirePointerInput(capture.get());
    }
    if (const auto focus = focused_.lock(); focus && !focus->IsEnabled()) {
        SetFocus({});
    }
    if (popup_) {
        if (const auto anchor = popup_->anchor_.lock(); anchor && !anchor->IsEnabled()) {
            ClosePopup(false);
        }
    }
    UpdatePointerCursor();
}

/**
 * @brief Inspect the current and nested input targets before a subtree is repurposed.
 * @param subtree Candidate reusable content.
 * @return True if focus, capture or an active route currently points into the subtree.
 */
bool ElementHost::HasInputInSubtree(const Element& subtree) const noexcept {
    const auto contains = [&](const Element* view) {
        for (; view; view = view->parent_) {
            if (view == &subtree) {
                return true;
            }
        }
        return false;
    };
    if (contains(focused_.lock().get()) || contains(captured_.lock().get()) ||
        (popup_ && contains(popup_->anchor_.lock().get()))) {
        return true;
    }
    for (auto dispatch = active_input_; dispatch; dispatch = dispatch->previous_) {
        /*
         * A listener can detach the target while the original ancestors still have default actions.
         */
        const auto& path = dispatch->path_;
        if (contains(path.back().get()) ||
            std::any_of(path.begin(), path.end(), [&](const auto& view) {
                return view.get() == &subtree;
            })) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Replace a hosted root and discard input captured by the old tree.
 * @param root New detached tree root.
 * @return True if installed.
 */
bool ElementHost::SetRoot(std::shared_ptr<Element> root) {
    if (root == root_) {
        return true;
    }
    if (!IsDetachedRoot(root.get())) {
        return false;
    }
    CancelScroll();
    auto previous = std::move(root_);
    UpdateHoverState(nullptr);
    previous->SetHost(nullptr);
    root_ = std::move(root);
    root_->SetHost(this);
    previous->StopAnimationTree();
    InvalidateAccessibilityTree();

    /*
     * Retire keyboard actions from the detached root, even when no editor had focus.
     */
    const auto session = ++focus_session_;
    ClosePopup(false);
    RetirePointerInput();

    /*
     * Cancellation can focus a view in the new tree or install another root.
     */
    if (focus_session_ == session) {
        SetFocus({});
    }
    Invalidate();
    return true;
}

/**
 * @brief Route focus navigation and editing commands through DOM listeners and the default handler.
 * @param event Platform edit event.
 * @return True when routed input was handled.
 */
bool ElementHost::OnTextInput(const TextInputEvent& event) {
    const bool dismiss = tooltip_visible_ && event.type_ == TextInputEvent::Type::COMMAND &&
                         event.command_ == TextCommand::ESCAPE && !popup_;
    ClearTooltip();
    if (dismiss) {
        return true;
    }
    const bool command = event.type_ == TextInputEvent::Type::COMMAND;
    const bool tab     = command && event.command_ == TextCommand::TAB;
    auto       view    = focused_.lock();
    if (view && (!view->CanReceiveFocus() || !GetTransformToWindow(*view))) {
        view.reset();
    }
    if (command && popup_ && !tab && !window_->IsInputBlocked() && !window_->IsClosed()) {
        /*
         * Retain the active level. Enter can synchronously close the entire cascade.
         */
        auto level = popup_;
        while (level->native_host_ && level->native_host_->popup_) {
            level = level->native_host_->popup_;
        }
        auto* menu = dynamic_cast<Detail::PopupCommandTarget*>(level->content_.get());
        if (menu && menu->HandlePopupCommand(event.command_)) {
            return true;
        }
    }
    if (view && command && !tab) {
        view->SetPointerFocus(false);
    }

    /*
     * Listeners may start a different keyboard session, even on the same element.
     */
    const auto session = focus_session_;
    const auto target  = view ? view : root_;
    if (!target->IsEnabled()) {
        return false;
    }
    if (!target->EmitEvent(
            command ? kKeyCommandEvent : kTextInputEvent,
            command ? ViewEvent::Value(event.command_) : ViewEvent::Value{})) {
        return true;
    }
    if (focus_session_ != session || window_->IsInputBlocked() || window_->IsClosed() ||
        (view && !GetTransformToWindow(*view))) {
        return true;
    }
    if (command && popup_ && event.command_ == TextCommand::ESCAPE) {
        if (view && view->QueryTextInputState(TextInputQuery::SUMMARY).GetMarkedLength() != 0 &&
            view->OnTextInput(event)) {
            window_->UpdateTextInput();
        } else {
            ClosePopup();
        }
        return true;
    }
    if (tab && (!view || !view->AcceptsTabInput())) {
        ClosePopup();
        return FocusNext(event.extend_);
    }
    if (!view) {
        return false;
    }
    if (event.type_ == TextInputEvent::Type::COMMAND &&
        (event.command_ == TextCommand::COPY || event.command_ == TextCommand::CUT ||
         event.command_ == TextCommand::PASTE)) {
        return HandleClipboard(event.command_, view);
    }
    if (!view->OnTextInput(event)) {
        return false;
    }
    window_->UpdateTextInput();
    return true;
}

/**
 * @brief Pass an untranslated key to the component owning scene focus.
 * @param event Native key identity.
 * @return True if the component owns the key's default behavior.
 */
bool ElementHost::OnKeyInput(const KeyEvent& event) {
    const auto view = focused_.lock();
    if (view && event.pressed_) {
        view->SetPointerFocus(false);
    }
    if (view && view->CanReceiveFocus() && GetTransformToWindow(*view) && view->OnKeyInput(event)) {
        return true;
    }
    const auto handler = shortcut_handler_;
    const auto allowed = [&] {
        return !popup_ && root_ && root_->IsEnabled() && !window_->IsClosed() &&
               !window_->IsInputBlocked();
    };
    if ((!handler && !bindings_) || !allowed()) {
        return false;
    }
    if (handler && (*handler)(event)) {
        return true;
    }

    /*
     * Keep platform editing commands and IME sessions local to the editor.
     */
    const auto bindings = bindings_;
    return bindings && allowed() && !QueryTextInputState(TextInputQuery::SUMMARY).enabled_ &&
           bindings->HandleKey(event);
}

/**
 * @brief Retain the shortcut owner during native focus-loss callbacks.
 * @param handler Optional cancellation handler.
 */
void ElementHost::SetShortcutCancelHandler(std::function<void()> handler) {
    shortcut_cancel_ =
        handler ? std::make_shared<std::function<void()>>(std::move(handler)) : nullptr;
}

/**
 * @brief Register scene shortcuts for keys left unhandled by the focused control.
 * @param handler Optional callback. Return true to consume the key before text translation.
 */
void ElementHost::SetShortcutHandler(std::function<bool(const KeyEvent&)> handler) {
    shortcut_handler_ =
        handler ? std::make_shared<std::function<bool(const KeyEvent&)>>(std::move(handler))
                : nullptr;
}

/**
 * @brief Discard a retired native session's preedit while preserving logical focus.
 */
void ElementHost::CancelTextComposition() noexcept {
    if (const auto view = focused_.lock()) {
        view->CancelTextComposition();
    }
}

/**
 * @brief Copy or cut a valid selection and guard asynchronous paste against stale editing state.
 * @param command Clipboard operation requested by native keyboard input.
 * @param view Currently focused input recipient.
 * @return True if the editor consumed the command.
 */
bool ElementHost::HandleClipboard(TextCommand command, const std::shared_ptr<Element>& view) {
#if defined(XOS_UI_RICH_CLIPBOARD)
    if (auto* editor = dynamic_cast<RichEditor*>(view.get())) {
        const auto [first, last] = editor->GetSelection();
        if (command != TextCommand::COPY && editor->IsReadOnly()) {
            return true;
        }

        /*
         * Clipboard component owns the native MIME representations on real desktops.
         */
        if (window_->application_ && command == TextCommand::PASTE) {
            auto result = Clipboard::Read(RichStrings::kClipboardDelta);
            if (result) {
                if (const auto bytes = result.GetValue().Get(RichStrings::kClipboardDelta)) {
                    const auto delta = std::string_view(
                        reinterpret_cast<const char*>(bytes->data()), bytes->size());
                    if (editor->ReplaceWithDelta(first, last - first, delta)) {
                        ++paste_request_;
                        window_->UpdateTextInput();
                        return true;
                    }
                }
            }
        } else if (window_->application_ && first < last) {
            const auto      delta     = editor->GetDelta(first, last - first);
            const auto      selection = view->ReadAccessibilityText(first, last - first);
            Clipboard::Data data;
            if (selection && !delta.empty() && !data.SetText(Detail::ToUtf8(*selection)) &&
                !data.Set(RichStrings::kClipboardDelta, std::as_bytes(std::span(delta))) &&
                !Clipboard::Write(data)) {
                if (command == TextCommand::CUT &&
                    editor->ReplaceWithDelta(first, last - first, kEmptyFileListJson)) {
                    window_->UpdateTextInput();
                }
                return true;
            }
        }
    }
#endif
    if (command == TextCommand::COPY) {
        if (const auto selection = view->ReadOnlyClipboardSelection()) {
            if (!selection->empty()) {
                static_cast<void>(window_->SetClipboardText(*selection));
            }
            return true;
        }
    }
    const auto query =
        command == TextCommand::PASTE ? TextInputQuery::SUMMARY : TextInputQuery::TEXT;
    const auto state = view->QueryTextInputState(query);
    if (!state.enabled_) {
        /*
         * A focused non-text control may have a structured paste operation.
         */
        return command == TextCommand::PASTE && view->OnTextInput(MakeTextCommand(command));
    }

    if (command == TextCommand::PASTE) {
        const auto request = ++paste_request_;
        static_cast<void>(window_->RequestClipboardText([host   = weak_from_this(),
                                                         target = std::weak_ptr<Element>(view),
                                                         request,
                                                         revision  = state.revision_,
                                                         multiline = state.multiline_](
                                                            std::optional<std::u16string> text) {
            auto owner  = host.lock();
            auto editor = target.lock();
            if (!text || text->empty() || !owner || !editor || owner->window_->IsInputBlocked() ||
                owner->paste_request_ != request || owner->focused_.lock() != editor ||
                !owner->GetTransformToWindow(*editor) ||
                editor->QueryTextInputState(TextInputQuery::SUMMARY).revision_ != revision) {
                return;
            }

            /*
             * Normalize desktop line endings and keep pasted text valid for single-line controls.
             */
            TextInputEvent edit;
            edit.type_ = TextInputEvent::Type::COMMIT;
            edit.text_.reserve(text->size());
            for (std::size_t index = 0; index < text->size(); ++index) {
                const auto unit = (*text)[index];
                if (unit == u'\r' || unit == u'\n' || unit == u'\u2028' || unit == u'\u2029') {
                    if (unit == u'\r' && index + 1 < text->size() && (*text)[index + 1] == u'\n') {
                        ++index;
                    }
                    edit.text_.push_back(multiline ? u'\n' : u' ');
                } else {
                    edit.text_.push_back(unit);
                }
            }
            owner->OnTextInput(edit);
        }));
        return true;
    }

    const auto [first, last] = std::minmax(state.anchor_, state.caret_);
    if (state.password_ || first == last || last > state.text_.size()) {
        return true;
    }
    const auto selection = std::u16string_view(state.text_).substr(first, last - first);
    if (window_->SetClipboardText(selection) && command == TextCommand::CUT &&
        focused_.lock() == view && GetTransformToWindow(*view) &&
        view->QueryTextInputState(TextInputQuery::SUMMARY).revision_ == state.revision_) {
        TextInputEvent edit;
        edit.type_        = TextInputEvent::Type::REPLACE;
        edit.replacement_ = std::pair(first, last);
        if (view->OnTextInput(edit)) {
            window_->UpdateTextInput();
        }
    }
    return true;
}

/**
 * @brief Convert the editor's candidate rectangle to native client coordinates.
 * @return Editing state of the live focused view.
 */
TextInputState ElementHost::GetTextInputState() const {
    return QueryTextInputState(TextInputQuery::FULL);
}

/**
 * @brief Return the requested editor state, mapping any candidate rectangle into the window.
 * @param query Requested text and candidate geometry.
 * @return Editing state of the live focused view.
 */
TextInputState ElementHost::QueryTextInputState(TextInputQuery query) const {
    if (auto view = focused_.lock()) {
        if (const auto transform = GetTransformToWindow(*view)) {
            auto state           = query == TextInputQuery::FULL ? view->GetTextInputState()
                                                                 : view->QueryTextInputState(query);
            state.focus_session_ = focus_session_;
            if (query == TextInputQuery::SUMMARY || query == TextInputQuery::TEXT ||
                (state.height_ <= 0 && (query == TextInputQuery::VISIBLE_CARET ||
                                        query == TextInputQuery::VISIBLE_SURROUNDING))) {
                return state;
            }
            if (transform->isTranslate()) {
                state.x_ += transform->getTranslateX();
                state.y_ += transform->getTranslateY();
            } else {
                const auto bounds =
                    transform->mapRect(SkRect::MakeXYWH(state.x_, state.y_, 1.f, state.height_));
                state.x_      = bounds.left();
                state.y_      = bounds.top();
                state.height_ = bounds.height();
            }
            return state;
        }
    }
    return {};
}

/**
 * @brief Commit a focus change before dispatching reentrant notifications.
 * @param view New keyboard recipient or null.
 * @param pointer Whether focus was requested by a pointer.
 * @return True when the new recipient is valid.
 */
bool ElementHost::SetFocus(std::shared_ptr<Element> view, bool pointer) {
    if (view && (!view->CanReceiveFocus() || !GetTransformToWindow(*view))) {
        return false;
    }
    auto previous = focused_.lock();
    if (previous == view) {
        if (view) {
            view->SetPointerFocus(pointer);
        }
        return true;
    }
    focused_ = view;
    ClearTooltip();
    const auto session = ++focus_session_;
    ++paste_request_;
    if (previous) {
        previous->SetInteractionFocused(false);
        previous->OnFocusChanged(false);
        static_cast<void>(previous->EmitEvent(kBlurEvent));
    }

    /*
     * A blur callback can supersede this transition, including by choosing the same view.
     */
    if (view && focus_session_ == session && view->IsEnabled() && GetTransformToWindow(*view)) {
        view->SetPointerFocus(pointer);
        view->SetInteractionFocused(true);
        view->OnFocusChanged(true);
        if (focus_session_ == session && GetTransformToWindow(*view)) {
            static_cast<void>(view->EmitEvent(kFocusEvent));
        }
    }
    window_->UpdateTextInput();
    if (focus_session_ == session) {
        window_->NotifyAccessibilityFocusChanged();
        if (!pointer && view) {
            ArmTooltip(view.get(), true);
        }
    }
    return true;
}

/**
 * @brief Traverse visible focusable controls in tree order and wrap at the ends.
 * @param backwards True to move to the preceding control.
 * @return True if a valid focus target exists.
 */
bool ElementHost::FocusNext(bool backwards) {
    std::vector<std::shared_ptr<Element>> focusable;
    auto collect = [&](const auto& self, const std::shared_ptr<Element>& view) -> void {
        if (!view->IsEnabled() || !view->IsPresented() || view->bounds_.isEmpty()) {
            return;
        }
        if (view->CanReceiveFocus()) {
            focusable.push_back(view);
        }
        const auto children = view->ReadLayoutChildren();
        if (!children) {
            return;
        }
        for (const auto& child : *children) {
            if (child->parent_ != view.get()) {
                continue;
            }
            self(self, child);
        }
    };
    collect(collect, root_);
    if (focusable.empty()) {
        return false;
    }
    auto current = std::find(focusable.begin(), focusable.end(), focused_.lock());
    if (backwards) {
        if (current == focusable.begin()) {
            current = focusable.end();
        }
        --current;
    } else if (current == focusable.end() || ++current == focusable.end()) {
        current = focusable.begin();
    }
    return SetFocus(*current);
}

/**
 * @brief Traverse a stable DOM-style path while listeners may mutate the live tree.
 * @param event Dispatch-local event.
 * @param host Optional host used to convert window coordinates.
 * @param hitPath Already-retained root-to-target path, or empty for a new path.
 * @param subscribed Subscribed.
 */
void ElementHost::DispatchEvent(
    ViewEvent&                                event,
    const ElementHost*                        host,
    std::span<const std::shared_ptr<Element>> hitPath,
    bool                                      subscribed) {
    if (!subscribed && !event.GetTarget().HasEventSubscriber(event.GetType())) {
        return;
    }

    /*
     * Ordinary pointer input already owns a stable route. Semantic and captured events
     * construct their route from the live tree before the first listener runs.
     */
    InputPath                                 ownedAncestors;
    std::shared_ptr<Element>                  ownedTarget;
    std::span<const std::shared_ptr<Element>> ancestors;
    if (hitPath.empty()) {
        ownedTarget = event.GetTarget().weak_from_this().lock();
        for (auto* parent = event.GetTarget().parent_; parent; parent = parent->parent_) {
            if (auto owned = parent->weak_from_this().lock()) {
                ownedAncestors.push_back(std::move(owned));
            }
        }
        std::ranges::reverse(ownedAncestors);
        ancestors = ownedAncestors;
    } else {
        ancestors = hitPath.first(hitPath.size() - 1);
    }

    const auto* pointer     = std::get_if<PointerEvent>(&event.value_);
    const auto  source      = pointer ? std::optional(*pointer) : std::nullopt;
    auto        targetPoint = source ? SkPoint::Make(source->x_, source->y_) : SkPoint::Make(0, 0);
    std::array<SkPoint, 12> inlinePoints;
    std::vector<SkPoint>    overflowPoints;
    std::span<SkPoint>      localPoints;
    if (host && source) {
        /*
         * Snapshot local points before callbacks can change the layout, transforms or stacking.
         */
        event.window_pointer_ = targetPoint;
        if (ancestors.size() <= inlinePoints.size()) {
            localPoints = std::span(inlinePoints).first(ancestors.size());
        } else {
            overflowPoints.resize(ancestors.size());
            localPoints = overflowPoints;
        }

        const auto              windowPoint = targetPoint;
        const Element*          parent      = nullptr;
        SkPoint                 translation{0, 0};
        std::optional<SkMatrix> localToWindow;
        const auto              advance = [&](const Element& view) {
            const auto offset = parent ? parent->GetChildOffset(view)
                                             : host->popup_ && host->popup_->content_.get() == &view
                                                 ? host->popup_->offset_
                                                 : SkPoint::Make(0, 0);
            parent            = &view;
            if (view.HasTransform()) {
                if (!localToWindow) {
                    localToWindow = SkMatrix::Translate(translation.x(), translation.y());
                }
                localToWindow->preConcat(view.GetParentTransform(offset));
            } else {
                const auto x = view.bounds_.left() + offset.x();
                const auto y = view.bounds_.top() + offset.y();
                if (!localToWindow) {
                    translation.offset(x, y);
                    return windowPoint - translation;
                }
                localToWindow->preTranslate(x, y);
            }
            const auto inverse = localToWindow->invert();
            return inverse ? inverse->mapPoint(windowPoint) : windowPoint;
        };
        for (std::size_t index = 0; index < ancestors.size(); ++index) {
            localPoints[index] = advance(*ancestors[index]);
        }
        targetPoint = advance(event.GetTarget());
    }

    const auto deliver = [&](Element& view, EventPhase phase, SkPoint point) {
        event.current_ = &view;
        event.phase_   = phase;
        if (source) {
            auto local   = *source;
            local.x_     = point.x();
            local.y_     = point.y();
            event.value_ = local;
        }
        if (phase == EventPhase::TARGET) {
            view.NotifyTarget(event);
        } else {
            view.Notify(event, phase);
        }
    };
    for (std::size_t index = 0; index < ancestors.size() && !event.propagation_stopped_; ++index) {
        deliver(
            *ancestors[index],
            EventPhase::CAPTURE,
            localPoints.empty() ? targetPoint : localPoints[index]);
    }
    if (!event.propagation_stopped_) {
        deliver(event.GetTarget(), EventPhase::TARGET, targetPoint);
    }
    for (auto index = ancestors.size(); index > 0 && !event.propagation_stopped_;) {
        --index;
        deliver(
            *ancestors[index],
            EventPhase::BUBBLE,
            localPoints.empty() ? targetPoint : localPoints[index]);
    }
}

/**
 * @brief Hit test using the same clip and offsets as the Skia drawing tree.
 * @param view Subtree root.
 * @param point Pointer in parent coordinates.
 * @param path Optional retained path for event dispatch.
 * @param mode Selection rule for candidate elements.
 * @return Deepest intersected view, or null when outside the clipped subtree.
 */
Element* ElementHost::Hit(
    const std::shared_ptr<Element>& view,
    SkPoint                         point,
    InputPath*                      path,
    HitTestMode                     mode) {
    if (!view->IsPresented()) {
        return nullptr;
    }
    if (view->HasTransform()) {
        const auto inverse = view->GetParentTransform().invert();
        if (!inverse) {
            return nullptr;
        }
        point = inverse->mapPoint(point);
        if (!SkRect::MakeWH(view->bounds_.width(), view->bounds_.height())
                 .contains(point.x(), point.y())) {
            return nullptr;
        }
    } else {
        if (!view->bounds_.contains(point.x(), point.y())) {
            return nullptr;
        }
        point.offset(-view->bounds_.left(), -view->bounds_.top());
    }
    if ((view->clip_to_outline_ || view->decoration_) && !view->ContainsLocalPoint(point)) {
        return nullptr;
    }
    if (path) {
        path->push_back(view);
    }
    if (mode == HitTestMode::ACCESSIBILITY) {
        if (view->GetAccessibilityRole() != AccessibilityRole::NONE) {
            return view.get();
        }
        if (!view->ExposesAccessibleDescendants()) {
            return nullptr;
        }
    } else if (mode == HitTestMode::INPUT && !view->IsEnabled()) {
        return view.get();
    }
    const auto stacked =
        view->indexed_children_ || (view->children_ && view->children_->layout_order_)
            ? view->ReadStackedChildren()
            : nullptr;
    const auto children =
        stacked ? std::span<const std::shared_ptr<Element>>(*stacked) : view->ReadChildren();
    const auto hitChild = [&](const std::shared_ptr<Element>& child) {
        return Hit(child, point - view->GetChildOffset(*child), path, mode);
    };

    /*
     * Keep directly hitting the top of an overlapping stack cheap.
     */
    constexpr std::size_t kTopChildren = 8;
    const auto            prefixEnd    = children.size() >= Element::spatial_index_min_children_
                                             ? children.size() - kTopChildren
                                             : 0;
    for (std::size_t end = children.size(); end > prefixEnd; --end) {
        if (auto* hit = hitChild(children[end - 1])) {
            return hit;
        }
    }
    if (prefixEnd != 0) {
        std::vector<int> candidates;
        if (view->FindChildHitCandidates(children, point, prefixEnd, candidates)) {
            for (const int ordinal : candidates) {
                if (auto* hit = Hit(children[ordinal], point, path, mode)) {
                    return hit;
                }
            }
        } else {
            for (std::size_t end = prefixEnd; end > 0; --end) {
                if (auto* hit = hitChild(children[end - 1])) {
                    return hit;
                }
            }
        }
    }
    if (mode == HitTestMode::INPUT && !view->HitTestSelf()) {
        if (path) {
            path->pop_back();
        }
        return nullptr;
    }
    return mode == HitTestMode::ACCESSIBILITY ? nullptr : view.get();
}

/**
 * @brief Resolve the transform shared by painting and window-local coordinate queries.
 * @param view Target needing a local coordinate transform.
 * @param requirePresented True when the lookup is for a visible hit or scene operation.
 * @return Local-to-window matrix when the target belongs to this host and meets the visibility
 * rule.
 */
std::optional<SkMatrix> ElementHost::GetTransformToWindow(
    const Element& view,
    bool           requirePresented) const noexcept {
    std::optional<SkMatrix> matrix;
    auto                    translation = SkPoint::Make(0, 0);
    for (const Element* current = &view; current; current = current->parent_) {
        if (requirePresented && !current->IsPresented()) {
            break;
        }
        const bool root   = current == root_.get();
        const bool popup  = popup_ && current == popup_->content_.get();
        const auto offset = popup              ? popup_->offset_
                            : current->parent_ ? current->parent_->GetChildOffset(*current)
                                               : SkPoint::Make(0, 0);
        if (current->HasTransform()) {
            if (!matrix) {
                matrix = SkMatrix::Translate(translation.x(), translation.y());
            }
            matrix->postConcat(current->GetParentTransform(offset));
        } else if (matrix) {
            matrix->postTranslate(
                current->bounds_.x() + offset.x(), current->bounds_.y() + offset.y());
        } else {
            translation.offset(current->bounds_.x(), current->bounds_.y());
            translation += offset;
        }
        if (root || popup) {
            if (matrix) {
                return matrix->isFinite() ? matrix : std::nullopt;
            }
            return translation.isFinite()
                       ? std::optional(SkMatrix::Translate(translation.x(), translation.y()))
                       : std::nullopt;
        }
    }
    return {};
}

}
