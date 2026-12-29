/**
 * @file window.cc
 * @brief Renders and schedules coalesced desktop frames.
 */

#include "window.h"

#include "application.h"
#include "pointer-event.h"
#include "resize-frame.h"
#include "text-input-event.h"
#include "unicode.h"
#include "window-client.h"
#include "window-options.h"

#include "common/functional/scope-exit.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkSurface.h"

#include <algorithm>
#include <utility>

namespace XOS::UI {

/**
 * @brief Initialize the window's redraw pacing.
 * @param options Initial window configuration.
 * @param transparentPopup True for popup composition with a transparent client surface.
 */
Window::Window(const WindowOptions& options, bool transparentPopup)
    : render_mode_(options.render_mode_),
      modal_(options.modal_),
      role_(options.GetRole()),
      owner_(options.owner_),
      vsync_(options.vsync_),
      draggable_(options.draggable_),
      closable_(options.closable_),
      minimizable_(options.minimizable_ && role_ == WindowRole::NORMAL),
      maximizable_(options.maximizable_ && options.resizable_ && role_ == WindowRole::NORMAL),
      caption_buttons_(
          !options.hide_titlebar_buttons_ &&
          (role_ == WindowRole::NORMAL ||
           (options.modal_ && options.custom_title_bar_ && !options.borderless_ &&
            options.extend_content_into_titlebar_)) &&
          (closable_ || minimizable_ || maximizable_)),
      transparent_(options.layered_ || transparentPopup),
      requested_backdrop_(options.backdrop_) {
    anchored_popup_                        = options.popup_placement_.has_value();
    focusable_                             = options.focusable_ && !anchored_popup_;
    keyboard_focused_                      = focusable_;
    client_title_bar_required_             = options.custom_title_bar_ && options.borderless_;
    appearance_.client_title_bar_required_ = client_title_bar_required_;
}

/**
 * @brief Report the default absence of native popup placement capability.
 * @return False for a window with no backend-specific implementation.
 */
bool Window::SupportsNativeToolPopup() const noexcept {
    return false;
}

/**
 * @brief Reject native placement on backends that do not implement it.
 * @param owner Unused parent window.
 * @param placement Unused popup geometry.
 * @return False because the request cannot be forwarded.
 */
bool Window::PositionNativeToolPopup(Window& owner, const ToolPopupPlacement& placement) {
    static_cast<void>(owner);
    static_cast<void>(placement);
    return false;
}

/**
 * @brief Leave platform resource release to the application by default.
 */
void Window::DismissNativeToolPopup() noexcept {
}

/**
 * @brief Destroy the shared window state.
 */
Window::~Window() = default;

/**
 * @brief Report that the default backend has no browser adapter.
 * @param ready Unused completion handler.
 * @return Null on unsupported platforms.
 */
std::shared_ptr<Detail::NativeWebView> Window::CreateNativeWebView(
    Detail::NativeWebView::ReadyCallback ready) {
    static_cast<void>(ready);
    return {};
}

/**
 * @brief Replace the weak client registration and invalidate its content.
 * @param client New client registration.
 */
void Window::SetClient(std::weak_ptr<WindowClient> client) noexcept {
    client_                       = std::move(client);
    accessibility_update_pending_ = true;
    RequestFrame();
}

/**
 * @brief Replace the window's optional receiver for application messages.
 * @param handler Owned receiver, or empty to clear it.
 */
void Window::SetWindowMessageHandler(WindowMessageHandler handler) {
    if (!IsClosed()) {
        window_message_handler_ =
            handler ? std::make_shared<WindowMessageHandler>(std::move(handler)) : nullptr;
    }
}

/**
 * @brief Dispatch an in-process message without going through native input handling.
 * @param message Borrowed message for this call.
 * @return True when the window is live and its receiver handled the message.
 */
bool Window::SendWindowMessage(const WindowMessage& message) {
    if (IsClosed()) {
        return false;
    }

    /*
     * A synchronous receiver can release the caller's last reference to this window.
     */
    const auto retained = weak_from_this().lock();
    return OnRecvMessage(message);
}

/**
 * @brief Transfer the message to the owning application's UI queue.
 * @param message Owned payload for the pending delivery.
 * @return True when the target is live and the application accepted the message.
 */
bool Window::PostWindowMessage(WindowMessage message) {
    return application_ && !IsClosed() &&
           application_->QueueWindowMessage(weak_from_this(), std::move(message));
}

/**
 * @brief Invoke the registered receiver while allowing it to replace its own callback.
 * @param message Borrowed message for the receiver.
 * @return True when a registered receiver handled the message.
 */
bool Window::OnRecvMessage(const WindowMessage& message) {
    const auto handler = window_message_handler_;
    return handler && (*handler)(message);
}

/**
 * @brief Forward component picking to the current client independently of input routing.
 * @param position Logical position within this window's client area.
 * @return Shared element from the current layout, or empty while closed or detached.
 */
std::shared_ptr<Element> Window::PickElement(SkPoint position) const {
    if (!IsClosed() && position.isFinite()) {
        if (const auto client = client_.lock()) {
            return client->PickElement(position);
        }
    }
    return {};
}

/**
 * @brief Check file-drop eligibility without invoking user callbacks during drag motion.
 * @param position Logical client point from a native drag session.
 * @return True when this window has an enabled file destination at the point.
 */
bool Window::CanDropFiles(SkPoint position) const noexcept {
    if (!IsClosed() && !IsInputBlocked() && position.isFinite()) {
        if (const auto client = client_.lock()) {
            try {
                return client->CanDropFiles(position);
            } catch (...) {
                return false;
            }
        }
    }
    return false;
}

/**
 * @brief Route a complete native drop and defer callback errors to the normal UI dispatcher.
 * @param event Owned platform drop data.
 * @return True when the client received the event.
 */
bool Window::DispatchFileDrop(FileDropEvent event) noexcept {
    if (!IsClosed() && !IsInputBlocked() && event.position_.isFinite() && !event.paths_.empty()) {
        if (const auto client = client_.lock()) {
            try {
                return client->OnFileDrop(std::move(event));
            } catch (...) {
                render_error_ = std::current_exception();
                ScheduleWork();
            }
        }
    }
    return false;
}

/**
 * @brief Forward on-demand accessibility enumeration to the live window client.
 * @return Visible semantic controls, or an empty list while input is blocked.
 */
std::vector<std::shared_ptr<Element>> Window::GetAccessibleElements() const {
    if (!IsClosed() && !IsInputBlocked()) {
        if (const auto client = client_.lock()) {
            return client->GetAccessibleElements();
        }
    }
    return {};
}

/**
 * @brief Hit test through the registered accessibility client.
 * @param position Logical position within this window's client area.
 * @return Accessible hit, or empty while closed, detached or input blocked.
 */
AccessibilityHit Window::HitTestAccessibility(SkPoint position) const {
    if (!IsClosed() && !IsInputBlocked()) {
        if (const auto client = client_.lock()) {
            return client->HitTestAccessibility(position);
        }
    }
    return {};
}

/**
 * @brief Resolve the current native accessibility attributes of a control.
 * @param element Candidate previously returned to the adapter.
 * @return Live properties, or empty when no longer accessible.
 */
std::optional<AccessibilityNode> Window::GetAccessibilityNode(const Element& element) const {
    return QueryAccessibilityNode(element, AccessibilityQuery::FULL);
}

/**
 * @brief Resolve live attributes while honoring the requested editable text scope.
 * @param element Candidate previously returned to the adapter.
 * @param query Properties needed by the adapter.
 * @return Live properties, or empty when no longer accessible.
 */
std::optional<AccessibilityNode> Window::QueryAccessibilityNode(
    const Element&     element,
    AccessibilityQuery query) const {
    if (!IsClosed() && !IsInputBlocked()) {
        if (const auto client = client_.lock()) {
            return client->QueryAccessibilityNode(element, query);
        }
    }
    return {};
}

/**
 * @brief Forward a bounded public text read to the live window client.
 * @param element Borrowed candidate editor.
 * @param first First UTF-16 code unit to read.
 * @param count UTF-16 length of the requested span.
 * @return Owned text, or empty when the control or range is unavailable.
 */
std::optional<std::u16string> Window::GetAccessibilityTextRange(
    const Element& element,
    std::size_t    first,
    std::size_t    count) const {
    if (!IsClosed() && !IsInputBlocked()) {
        if (const auto client = client_.lock()) {
            return client->GetAccessibilityTextRange(element, first, count);
        }
    }
    return {};
}

/**
 * @brief Forward an accessibility geometry query to the current window client.
 * @param element Borrowed candidate editor.
 * @param first First UTF-16 code unit in the range.
 * @param count UTF-16 length, or zero for an insertion point.
 * @return Visible window-local bounds when the client can resolve them.
 */
std::optional<SkRect> Window::GetAccessibilityTextBounds(
    const Element& element,
    std::size_t    first,
    std::size_t    count) const {
    if (!IsClosed() && !IsInputBlocked()) {
        if (const auto client = client_.lock()) {
            return client->GetAccessibilityTextBounds(element, first, count);
        }
    }
    return {};
}

/**
 * @brief Forward a visual line query to the active window client.
 * @param element Borrowed candidate editor.
 * @param query Whether to resolve a line number or a UTF-16 offset.
 * @param position Zero-based value for the requested query.
 * @return Visual line with its committed range when available.
 */
std::optional<AccessibilityTextLine> Window::GetAccessibilityTextLine(
    const Element&             element,
    AccessibilityTextLineQuery query,
    std::size_t                position) const {
    if (!IsClosed() && !IsInputBlocked()) {
        if (const auto client = client_.lock()) {
            return client->GetAccessibilityTextLine(element, query, position);
        }
    }
    return {};
}

/**
 * @brief Forward a selection change while the window accepts accessibility actions.
 * @param element Borrowed candidate editor.
 * @param first First UTF-16 code unit in the selection.
 * @param count UTF-16 selection length.
 * @return True when the live client accepted the selection.
 */
bool Window::SetAccessibilityTextSelection(Element& element, std::size_t first, std::size_t count) {
    if (!IsClosed() && !IsInputBlocked()) {
        if (const auto client = client_.lock()) {
            return client->SetAccessibilityTextSelection(element, first, count);
        }
    }
    return false;
}

/**
 * @brief Read a row through the current client without consulting a realized view.
 * @param list Owning accessible element.
 * @param row Logical identity supplied by the adapter.
 * @return Row properties, or empty when unavailable.
 */
std::optional<AccessibilityNode> Window::GetAccessibilityRow(
    const Element&     list,
    AccessibilityRowId row) const {
    if (!IsClosed() && !IsInputBlocked()) {
        if (const auto client = client_.lock()) {
            return client->GetAccessibilityRow(list, row);
        }
    }
    return {};
}

/**
 * @brief Forward a row operation while the window accepts accessibility input.
 * @param list Owning accessible element.
 * @param row Logical identity supplied by the adapter.
 * @param action Requested semantic action.
 * @return True when the current client handles the action.
 */
bool Window::PerformAccessibilityRowAction(
    Element&            list,
    AccessibilityRowId  row,
    AccessibilityAction action) {
    if (!IsClosed() && !IsInputBlocked()) {
        if (const auto client = client_.lock()) {
            return client->PerformAccessibilityRowAction(list, row, action);
        }
    }
    return false;
}

/**
 * @brief Resolve logical keyboard focus through the current window client.
 * @return Focused accessible control, or empty when input is blocked.
 */
std::shared_ptr<Element> Window::GetAccessibleFocus() const {
    if (!IsClosed() && !IsInputBlocked()) {
        if (const auto client = client_.lock()) {
            return client->GetAccessibleFocus();
        }
    }
    return {};
}

/**
 * @brief Reject stale or blocked actions before handing off to the client.
 * @param element Target named by the native adapter.
 * @param action Action selected by the user.
 * @param text UTF-16 replacement for SET_TEXT.
 * @return True when the registered client dispatches it.
 */
bool Window::PerformAccessibilityAction(
    Element&            element,
    AccessibilityAction action,
    std::u16string_view text) {
    if (!IsClosed() && !IsInputBlocked()) {
        if (const auto client = client_.lock()) {
            return client->PerformAccessibilityAction(element, action, text);
        }
    }
    return false;
}

/**
 * @brief Set an enabled, visible slider to a finite value in [0, 1].
 * @param element Element receiving the operation.
 * @param value Accessibility range value to apply.
 * @return True if the change to accessibility range value was accepted.
 */
bool Window::SetAccessibilityRangeValue(Element& element, double value) {
    if (IsClosed() || IsInputBlocked()) {
        return false;
    }
    if (const auto client = client_.lock()) {
        return client->SetAccessibilityRangeValue(element, value);
    }
    return false;
}

/**
 * @brief Forward a settled logical focus change to its native accessibility adapter.
 */
void Window::NotifyAccessibilityFocusChanged() {
    if (!IsClosed()) {
        OnAccessibilityFocusChanged();
    }
}

/**
 * @brief Accept focus updates on backends without an accessibility adapter.
 */
void Window::OnAccessibilityFocusChanged() {
}

/**
 * @brief Keep one pending native update until a frame publishes the new accessibility state.
 */
void Window::MarkAccessibilityTreeChanged() noexcept {
    accessibility_update_pending_ = true;
}

/**
 * @brief Leave native announcements to backends with an accessibility adapter.
 */
void Window::OnAccessibilityTreeChanged() noexcept {
}

/**
 * @brief Apply a title to the current native window.
 * @param title Borrowed UTF-8 title.
 */
void Window::SetTitle(std::string_view title) {
    if (!IsClosed()) {
        SetNativeTitle(title);
    }
}

/**
 * @brief Update the native cursor when the style selected by the client changes.
 * @param cursor Resolved shape, image and hotspot.
 */
void Window::SetCursor(const Cursor& cursor) {
    if (!IsClosed() && cursor != cursor_) {
        cursor_ = cursor;
        SetNativeCursor(cursor_);
    }
}

/**
 * @brief Retrieve the style to use when the native pointer enters.
 * @return Borrowed current style.
 */
const Cursor& Window::GetCursor() const noexcept {
    return cursor_;
}

/**
 * @brief Forward custom caption controls through the same close and modal policy as native ones.
 * @param action Requested operation.
 * @return True when accepted by the window or its native backend.
 */
bool Window::PerformFrameAction(WindowFrameAction action) {
    if (IsClosed() || IsInputBlocked() || !AllowsFrameAction(action)) {
        return false;
    }
    if (action == WindowFrameAction::CLOSE) {
        return RequestClose();
    }
    if (action != WindowFrameAction::HIDE) {
        return PerformNativeFrameAction(action);
    }
    const auto keep = weak_from_this().lock();
    if (!PerformNativeFrameAction(action)) {
        return false;
    }
    ReleaseTileCaches();
    return true;
}

/**
 * @brief Persistent caption policy. Modal blocking is applied separately during dispatch.
 * @param action Action to perform.
 * @return True when the requested capability is available.
 */
bool Window::AllowsFrameAction(WindowFrameAction action) const noexcept {
    switch (action) {
    case WindowFrameAction::ACTIVATE:        return focusable_;
    case WindowFrameAction::CLOSE:           return closable_;
    case WindowFrameAction::MINIMIZE:        return minimizable_;
    case WindowFrameAction::TOGGLE_MAXIMIZE:
    case WindowFrameAction::MAXIMIZE:        return maximizable_;
    default:                                 return true;
    }
}

/**
 * @brief Forward maximization through the shared window policy.
 * @return True when the request is accepted or forwarded.
 */
bool Window::Maximize() {
    return PerformFrameAction(WindowFrameAction::MAXIMIZE);
}

/**
 * @brief Forward minimization through the shared window policy.
 * @return True when the request is accepted or forwarded.
 */
bool Window::Minimize() {
    return PerformFrameAction(WindowFrameAction::MINIMIZE);
}

/**
 * @brief Forward a restore through the shared window policy.
 * @return True when the request is accepted or forwarded.
 */
bool Window::Restore() {
    return PerformFrameAction(WindowFrameAction::RESTORE);
}

/**
 * @brief Raise a live, unblocked window using native ordering.
 * @return True when the request is accepted or forwarded.
 */
bool Window::BringToTop() {
    return PerformFrameAction(WindowFrameAction::BRING_TO_TOP);
}

/**
 * @brief Request persistent ordering for a live, unblocked window.
 * @param enabled True to use the elevated stacking level.
 * @return True when the platform accepts or forwards the request.
 */
bool Window::SetAlwaysOnTop(bool enabled) {
    return !IsClosed() && !IsInputBlocked() && SetNativeAlwaysOnTop(enabled);
}

/**
 * @brief Allow non-native test and embedded windows to decline unsupported frame actions.
 * @param action Requested operation.
 * @return False for the default implementation.
 */
bool Window::PerformNativeFrameAction(WindowFrameAction action) {
    static_cast<void>(action);
    return false;
}

/**
 * @brief Decline stacking changes in embedded or unsupported window backends.
 * @param enabled Requested stacking policy.
 * @return False when the backend has no persistent stacking support.
 */
bool Window::SetNativeAlwaysOnTop(bool enabled) {
    static_cast<void>(enabled);
    return false;
}

/**
 * @brief Accept cursor updates for platform-independent or headless window implementations.
 * @param cursor Requested style.
 */
void Window::SetNativeCursor(const Cursor& cursor) {
    static_cast<void>(cursor);
}

/**
 * @brief Clear the native pointer's last in-window position from the client.
 */
void Window::DispatchPointerLeave() {
    const auto keep = weak_from_this().lock();
    if (!IsClosed() && std::exchange(pointer_inside_, false)) {
        const auto last = last_pointer_;
        NotifyPointerHandler(PointerPhase::LEAVE, last);
    }
    if (!IsClosed() && !pointer_inside_) {
        if (auto client = client_.lock()) {
            client->OnPointerLeave();
        }
    }
}

/**
 * @brief Query the drawable properties.
 * @return Current properties, or an empty drawable after close.
 */
WindowMetrics Window::GetMetrics() const noexcept {
    if (IsClosed()) {
        return {};
    }

    /*
     * During a native prepaint the proposed client may differ from the live window.
     */
    return rendering_ ? GetFrameMetrics() : GetNativeMetrics();
}

/**
 * @brief Forward the current editor state to the native input method.
 */
void Window::UpdateTextInput() {
    if (!IsClosed()) {
        UpdateNativeTextInput(QueryTextInput(GetTextInputUpdateQuery()));
    }
}

/**
 * @brief Send an input method event to the live client.
 * @param event Borrowed native text event.
 * @return True when handled by the window client.
 */
bool Window::DispatchTextInput(const TextInputEvent& event) {
    if (!focusable_ || IsInputBlocked()) {
        return true;
    }
    if (!IsClosed()) {
        if (auto client = client_.lock()) {
            return client->OnTextInput(event);
        }
    }
    return false;
}

/**
 * @brief Offer an untranslated key to the live client while native focus is active.
 * @param event Borrowed key data.
 * @return True if handled or blocked by a modal window.
 */
bool Window::DispatchKeyInput(const KeyEvent& event) {
    if (IsInputBlocked()) {
        return true;
    }
    if (!IsClosed() && HasNativeKeyboardFocus()) {
        if (const auto client = client_.lock()) {
            return client->OnKeyInput(event);
        }
    }
    return false;
}

/**
 * @brief End the current preedit separately from user editing and modal input filtering.
 */
void Window::CancelTextComposition() noexcept {
    if (auto client = client_.lock()) {
        client->CancelTextComposition();
    }
}

/**
 * @brief Snapshot the focused editor's state.
 * @param query Requested text and candidate geometry.
 * @return Active client context, or a disabled context.
 */
TextInputState Window::QueryTextInput(TextInputQuery query) const {
    if (IsInputBlocked()) {
        return {};
    }
    if (auto client = client_.lock()) {
        return client->QueryTextInputState(query);
    }
    return {};
}

/**
 * @brief Preserve the full update contract for an unspecialized native backend.
 * @return Full text context, including candidate placement.
 */
TextInputQuery Window::GetTextInputUpdateQuery() const noexcept {
    return TextInputQuery::FULL;
}

/**
 * @brief Accept editor updates on platforms which need no explicit refresh.
 * @param state Current portable input method context.
 */
void Window::UpdateNativeTextInput(const TextInputState& state) {
    static_cast<void>(state);
}

/**
 * @brief Validate and publish system clipboard text on behalf of a live window.
 * @param text Borrowed UTF-16 text.
 * @return True if the write was accepted.
 */
bool Window::SetClipboardText(std::u16string_view text) {
    return !IsClosed() && !text.empty() && text.size() <= Detail::kClipboardTextLimit &&
           text.find(u'\0') == std::u16string_view::npos && Detail::IsWellFormedUtf16(text) &&
           SetNativeClipboardText(text);
}

/**
 * @brief Bind clipboard delivery to the lifetime of this live window.
 * @param callback Owning result receiver.
 * @return True when the backend accepted the request.
 */
bool Window::RequestClipboardText(ClipboardTextCallback callback) {
    if (IsClosed() || !callback || weak_from_this().expired()) {
        return false;
    }
    return RequestNativeClipboardText([window = weak_from_this(), callback = std::move(callback)](
                                          std::optional<std::u16string> text) mutable {
        if (auto owner = window.lock(); owner && !owner->IsClosed()) {
            if (text &&
                (text->size() > Detail::kClipboardTextLimit ||
                 text->find(u'\0') != std::u16string::npos || !Detail::IsWellFormedUtf16(*text))) {
                text.reset();
            }
            auto receiver = std::exchange(callback, {});
            if (receiver) {
                receiver(std::move(text));
            }
        }
    });
}

/**
 * @brief Query the currently registered window client.
 * @return True while the client still exists.
 */
bool Window::HasClient() const noexcept {
    return !client_.expired();
}

/**
 * @brief Default to unavailable platform clipboard writes.
 * @param text Borrowed clipboard text.
 * @return False if no native backend implements writes.
 */
bool Window::SetNativeClipboardText(std::u16string_view text) {
    static_cast<void>(text);
    return false;
}

/**
 * @brief Default to unavailable platform clipboard reads.
 * @param callback Result handler for an accepted read.
 * @return False if no native backend implements reads.
 */
bool Window::RequestNativeClipboardText(ClipboardTextCallback callback) {
    static_cast<void>(callback);
    return false;
}

/**
 * @brief Release idle tile caches on the UI thread without requesting a repaint.
 */
void Window::ReleaseTileCaches() noexcept {
    if (const auto client = client_.lock()) {
        client->OnReleaseTileCaches();
    }
}

/**
 * @brief Coalesce an invalidation into the next eligible draw.
 */
void Window::RequestFrame() noexcept {
    pending_region_.reset();
    dirty_             = true;
    vsync_unavailable_ = false;

    /*
     * FinishRendering checks pending damage after callbacks, including nested event pumps.
     * A renderer-owned window already waiting for its output clock is woken by SignalVSync.
     */
    if (!rendering_ && !(waiting_for_vsync_ && render_mode_ == RenderMode::EXTERNAL)) {
        ScheduleWork();
    }
}

/**
 * @brief Invalidate a bounded client region, in logical coordinates. Unknown damage wins.
 * @param damage Region requiring a repaint.
 */
void Window::RequestFrameRegion(SkRect damage) noexcept {
    if (!damage.isFinite() || damage.isEmpty() || (dirty_ && !pending_region_)) {
        RequestFrame();
        return;
    }
    if (pending_region_) {
        damage.join(*pending_region_);
    }
    RequestFrame();
    pending_region_ = damage;
}

/**
 * @brief Keep one deadline for the earliest view that needs a time-dependent redraw.
 * @param due Earliest monotonic time at which the next paint is useful.
 */
void Window::RequestFrameAt(Clock::time_point due) noexcept {
    if (!scheduled_frame_ || due < *scheduled_frame_) {
        scheduled_frame_ = due;
        if (application_) {
            application_->ScheduleWork(due);
        }
    }
}

/**
 * @brief Consume an elapsed view deadline as ordinary frame damage.
 * @param now Monotonic time at which drawing can be considered.
 */
void Window::PromoteFrameDeadline(Clock::time_point now) noexcept {
    if (scheduled_frame_ && *scheduled_frame_ <= now) {
        scheduled_frame_.reset();
        pending_region_.reset();
        dirty_ = true;
    }
}

/**
 * @brief Make changed drawable geometry eligible without waiting for the next display tick.
 */
void Window::RequestGeometryFrame() noexcept {
    ++placement_revision_;
    geometry_changed_at_ = frame_submission_callback_ ? std::optional(Clock::now()) : std::nullopt;
    RetryGeometryFrame();
}

/**
 * @brief Reschedule the latest geometry without discarding the original native notification time.
 */
void Window::RetryGeometryFrame() noexcept {
    geometry_dirty_    = true;
    vsync_unavailable_ = false;
    ScheduleWork();
}

/**
 * @brief Render on the UI thread when the backend has no separate paint event.
 */
void Window::ScheduleNativePaint() {
    PaintNativeFrame(false);
}

/**
 * @brief Dispatch a ready frame or a native geometry update.
 * @param exposed True when the platform needs pixels for an exposure.
 * @param resizeFrame Optional handoff for a native client size change.
 */
void Window::PaintNativeFrame(bool exposed, Detail::ResizeFrame* resizeFrame) {
    if (render_mode_ == RenderMode::EXTERNAL) {
        /*
         * A native expose may request pixels; only the display clock grants submission.
         */
        if (exposed && !IsClosed()) {
            RequestFrame();
        }
        return;
    }
    if (rendering_ || render_error_ || IsClosed() ||
        (!native_paint_pending_ && !geometry_dirty_ && !vsync_ready_ && !exposed)) {
        return;
    }
    native_paint_pending_ = false;
    PaintFrame(exposed, resizeFrame);
}

/**
 * @brief Render within native dispatch and defer exceptions to the application pump.
 * @param exposed True when the platform requests repaint of an exposed area.
 * @param resizeFrame Optional handoff for a native client size change.
 */
void Window::PaintFromNativeCallback(bool exposed, Detail::ResizeFrame* resizeFrame) noexcept {
    const auto retained = weak_from_this().lock();
    try {
        PaintNativeFrame(exposed, resizeFrame);
    } catch (...) {
        render_error_ = std::current_exception();
        ScheduleWork();
    }
}

/**
 * @brief Update native focus and schedule a frame when client content depends on it.
 * @param focused True for the native keyboard recipient.
 */
void Window::SetNativeKeyboardFocus(bool focused) noexcept {
    focused = focused && focusable_;
    if (keyboard_focused_ != focused) {
        keyboard_focused_ = focused;
        if (glass_.inactive_tint_) {
            RequestFrame();
        }
        if (const auto client = client_.lock()) {
            client->OnWindowKeyboardActivityChanged();
            if (client->NeedsPaintOnKeyboardFocusChange()) {
                RequestFrame();
            }
        }
    }
}

/**
 * @brief Publish a changed native appearance to the attached observer.
 * @param appearance System preferences resolved for this window.
 */
void Window::SetNativeAppearance(WindowAppearance appearance) noexcept {
    appearance.client_title_bar_required_ = client_title_bar_required_;
    if (IsClosed() || appearance_ == appearance) {
        return;
    }
    appearance_ = appearance;
    RequestFrame();
    if (const auto callback = appearance_callback_) {
        try {
            (*callback)(appearance);
        } catch (...) {
            render_error_ = std::current_exception();
            ScheduleWork();
        }
    }
}

/**
 * @brief Republish the cached appearance with the negotiated decoration state.
 * @param required True when the client must provide the title bar.
 */
void Window::SetClientTitleBarRequired(bool required) noexcept {
    client_title_bar_required_ = required;
    SetNativeAppearance(appearance_);
}

/**
 * @brief Read the window's latest native keyboard focus.
 * @return True while the window is the platform keyboard recipient.
 */
bool Window::HasNativeKeyboardFocus() const noexcept {
    return keyboard_focused_;
}

/**
 * @brief Schedule the next window work batch while the native owner is attached.
 */
void Window::ScheduleWork() noexcept {
    if (application_) {
        application_->ScheduleWork();
    }
}

/**
 * @brief Start one native window move from the live pointer-down dispatch.
 * @return True when delivered to the system.
 */
bool Window::BeginMove() {
    if (IsClosed() || !draggable_ || !move_press_ || IsInputBlocked()) {
        return false;
    }
    move_press_ = false;
#if defined(__linux__)
    /*
     * X11 and Wayland supply individual presses, unlike WM_LBUTTONDBLCLK
     * and AppKit's native clickCount. Only count unhandled drag-region hits.
     */
    const auto now   = Clock::now();
    const auto point = SkPoint::Make(last_pointer_.x_, last_pointer_.y_);
    if (last_drag_press_ != Clock::time_point{} &&
        now - last_drag_press_ <= std::chrono::milliseconds(400) &&
        SkPoint::Distance(point, last_drag_point_) <= 5) {
        last_drag_press_ = {};
        return PerformFrameAction(WindowFrameAction::TOGGLE_MAXIMIZE);
    }
    last_drag_point_ = point;
    last_drag_press_ = now;
#endif
    return BeginNativeMove();
}

/**
 * @brief Leave content dragging unavailable on backends with no native operation.
 * @return False when a host move is unavailable.
 */
bool Window::BeginNativeMove() {
    return false;
}

/**
 * @brief Walk the owner chain to resolve the active modal branch.
 * @return True when this window must temporarily refuse user input.
 */
bool Window::IsInputBlocked() const noexcept {
    if (auto dialog = modal_child_.lock(); dialog && !dialog->IsClosed()) {
        return true;
    }
    const auto* branch = this;
    for (auto ancestor = owner_.lock(); ancestor;) {
        if (auto dialog = ancestor->modal_child_.lock();
            dialog && dialog.get() != branch && !dialog->IsClosed()) {
            return true;
        }
        branch   = ancestor.get();
        ancestor = ancestor->owner_.lock();
    }
    return false;
}

/**
 * @brief Report the window's modality independently of its own input-block state.
 * @return True when this window was opened as a modal dependent.
 */
bool Window::IsModal() const noexcept {
    return modal_;
}

/**
 * @brief Cancel captured gestures and update native input state after a modal transition.
 */
void Window::UpdateModalInput() {
    const bool blocked = IsInputBlocked();
    if (IsClosed() || native_input_blocked_ == blocked) {
        return;
    }
    native_input_blocked_ = blocked;
    if (blocked) {
        DispatchPointer({PointerEvent::Type::CANCEL});
    }
    if (!IsClosed() && native_input_blocked_ == blocked) {
        UpdateNativeInputBlocked(blocked);
        if (const auto client = client_.lock()) {
            client->OnWindowKeyboardActivityChanged();
        }
        UpdateTextInput();
        accessibility_update_pending_ = true;
        RequestFrame();
    }
}

/**
 * @brief Use shared input gating on platforms that do not expose native disabling.
 * @param blocked Current modal state.
 */
void Window::UpdateNativeInputBlocked(bool blocked) {
    static_cast<void>(blocked);
}

/**
 * @brief Return an owner that is still usable on the UI thread.
 * @return Shared owner or null after closing.
 */
std::shared_ptr<Window> Window::GetOwner() const noexcept {
    auto owner = owner_.lock();
    return !closed_ && owner && !owner->IsClosed() ? owner : nullptr;
}

/**
 * @brief Check for a native display clock while this window is live.
 * @return True when native VSync is available.
 */
bool Window::HasVSync() const noexcept {
    return !IsClosed() && HasNativeVSync();
}

/**
 * @brief Queue a callback driven solely by a native display tick.
 * @param callback Receiver for the next monotonic frame timestamp.
 * @return True on success, false for an empty callback or absent native clock.
 */
bool Window::RequestVSync(VSyncCallback callback) {
    return QueueDisplayTick(std::move(callback), true);
}

/**
 * @brief Wake only exclusive windows when a native desktop layout notification arrives.
 */
void Window::NotifyDesktopPlacementChanged() noexcept {
    if (render_mode_ == RenderMode::EXTERNAL) {
        ++placement_revision_;
        RequestFrame();
    }
}

/**
 * @brief Retain existing pixels when only the native window origin changed.
 * @return True if the operation succeeds.
 */
bool Window::NeedsPaintOnWindowMove() const noexcept {
    const auto client = client_.lock();
    return client && client->NeedsPaintOnWindowMove();
}

/**
 * @brief Keep ordinary UI painting and exclusive presentation on disjoint submission paths.
 * @param callback Handler for subsequent notifications.
 */
void Window::SetExternalFrameHandler(VSyncCallback callback) {
    if (render_mode_ != RenderMode::EXTERNAL) {
        throw std::logic_error("An external producer requires an external window");
    }
    external_frame_ = callback ? std::make_shared<VSyncCallback>(std::move(callback)) : nullptr;
    ResetVSync();
    if (external_frame_) {
        RequestFrame();
    }
}

/**
 * @brief Several animated elements or intervening exposures need only one pending paint.
 * @return True if the operation succeeds.
 */
bool Window::RequestAnimationFrame() {
    if (!HasVSync()) {
        return false;
    }
    if (!vsync_paint_requested_ || vsync_unavailable_) {
        /*
         * All animated elements share one armed tick. A frame-only request needs no callback
         * allocation.
         */
        vsync_paint_requested_ = true;
        vsync_unavailable_     = false;
        ScheduleWork();
    }
    return true;
}

/**
 * @brief Deliver a display tick without imposing new damage on the window.
 * @param callback Receiver called before any eligible drawing on the tick.
 * @return True when the native display clock can deliver the callback.
 */
bool Window::RequestDisplayTick(VSyncCallback callback) {
    return QueueDisplayTick(std::move(callback), false);
}

/**
 * @brief Coalesce clock requests while preserving each callback and any repaint request.
 * @param callback Receiver for the next native tick.
 * @param repaint True when the request needs layout and drawing even without damage.
 * @return True if queued successfully.
 */
bool Window::QueueDisplayTick(VSyncCallback callback, bool repaint) {
    if (!callback || !HasVSync()) {
        return false;
    }
    vsync_callbacks_.push_back(std::move(callback));
    vsync_paint_requested_ |= repaint;
    vsync_unavailable_ = false;
    ScheduleWork();
    return true;
}

/**
 * @brief Update the ordinary frame pacing preference.
 * @param enabled True to request display-paced invalidation.
 */
void Window::SetVSyncEnabled(bool enabled) noexcept {
    vsync_ = enabled;
    if (!vsync_ && !HasPendingDisplayCallbacks()) {
        ResetVSync();
    }
    ScheduleWork();
}

/**
 * @brief Query the ordinary frame pacing preference.
 * @return True when invalidations use display pacing.
 */
bool Window::IsVSyncEnabled() const noexcept {
    return vsync_;
}

/**
 * @brief Install a replaceable close decision for the current window.
 * @param handler Callback to retain while a request is being dispatched.
 */
void Window::SetCloseHandler(std::function<bool()> handler) {
    close_handler_ =
        handler ? std::make_shared<std::function<bool()>>(std::move(handler)) : nullptr;
}

/**
 * @brief Process a close request without bypassing application policy.
 * @return True once closure is requested or the window is already closing.
 */
bool Window::RequestClose() {
    if (IsClosed()) {
        return true;
    }
    if (!closable_ || closing_ || IsInputBlocked()) {
        return false;
    }
    closing_ = true;
    XOS::Common::ScopeExit decision([&]() noexcept { closing_ = false; });
    const auto             handler = close_handler_;
    if (!handler || (*handler)()) {
        Close();
    }
    return IsClosed();
}

/**
 * @brief Defer native teardown until the current dispatch batch ends.
 */
void Window::Close() noexcept {
    if (!closed_) {
        closed_ = true;
        if (application_) {
            application_->retirement_pending_ = true;
        }
        DismissNativeToolPopup();
        ScheduleWork();
    }
}

/**
 * @brief Query the close flag.
 * @return True once closure has been requested.
 */
bool Window::IsClosed() const noexcept {
    if (auto owner = owner_.lock()) {
        return closed_ || owner->IsClosed();
    }
    return closed_;
}

/**
 * @brief Observe client-area boundary changes and input without replacing the view host.
 * @param handler Callback to register for the requested operation.
 */
void Window::SetPointerHandler(PointerHandler handler) {
    pointer_handler_ = handler ? std::make_shared<PointerHandler>(std::move(handler)) : nullptr;
}

/**
 * @brief Forward a pointer phase to the current window observer.
 * @param phase Entry, leave or input notification.
 * @param event Borrowed pointer sample in client coordinates.
 */
void Window::NotifyPointerHandler(PointerPhase phase, const PointerEvent& event) {
    if (auto handler = pointer_handler_) {
        (*handler)(phase, event);
    }
}

/**
 * @brief Pair each auxiliary drag with the button that captured it.
 * @param event Middle or right button transition in logical client coordinates.
 * @return True for a captured transition or an unrelated button during a grab.
 */
bool Window::DispatchAuxiliaryButton(PointerEvent event) {
    using Type = PointerEvent::Type;
    if (auxiliary_drag_) {
        if (event.type_ != Type::UP || event.button_ != *auxiliary_drag_) {
            return true;
        }
        auxiliary_drag_.reset();
    } else {
        const auto client = client_.lock();
        if (event.type_ != Type::DOWN || IsClosed() || IsInputBlocked() || !client ||
            !client->CanStartAuxiliaryDrag(SkPoint::Make(event.x_, event.y_))) {
            return false;
        }
        auxiliary_drag_ = event.button_;
    }
    DispatchPointer(event);
    return true;
}

/**
 * @brief Deliver input through a temporary strong client reference.
 * @param event Input in window coordinates.
 */
void Window::DispatchPointer(PointerEvent event) {
    using Type = PointerEvent::Type;
    if (event.type_ == Type::CANCEL) {
        auxiliary_drag_.reset();
    } else if (auxiliary_drag_) {
        if (event.type_ == Type::MOVE) {
            event.button_ = *auxiliary_drag_;
        } else if (
            (event.type_ == Type::DOWN || event.type_ == Type::UP) &&
            event.button_ != *auxiliary_drag_) {
            return;
        }
    }
    const auto keep = weak_from_this().lock();
    if (IsClosed() || (event.type_ != PointerEvent::Type::CANCEL && IsInputBlocked())) {
        return;
    }
    if (event.UpdatesPointerPosition()) {
        const auto metrics = GetNativeMetrics();
        const bool inside  = metrics.IsDrawable() && event.x_ >= 0 && event.y_ >= 0 &&
                            event.x_ < metrics.GetLogicalWidth() &&
                            event.y_ < metrics.GetLogicalHeight();
        if (inside) {
            last_pointer_ = event;
            if (!std::exchange(pointer_inside_, true)) {
                NotifyPointerHandler(PointerPhase::ENTER, event);
            }
        } else if (
            pointer_inside_ &&
            (event.type_ == PointerEvent::Type::MOVE || event.type_ == PointerEvent::Type::UP)) {
            /*
             * A captured release can be the first packet beyond the client edge.
             */
            DispatchPointerLeave();
        }
    }
    if (!IsClosed()) {
        NotifyPointerHandler(PointerPhase::INPUT, event);
    }
    if (!IsClosed() && (event.type_ == PointerEvent::Type::CANCEL || !IsInputBlocked())) {
        if (auto client = client_.lock()) {
            const bool previous =
                std::exchange(move_press_, event.type_ == PointerEvent::Type::DOWN);
            XOS::Common::ScopeExit restore([&]() noexcept { move_press_ = previous; });
            client->OnPointer(event);
        }
    }
}

/**
 * @brief Release a frame waiting for a display tick and wake the native paint dispatcher.
 * @param sequence Native refresh counter when supplied by the display backend.
 * @param nativeTimeUs Display-server timestamp in microseconds when supplied by the backend.
 * @param posted Local enqueue time for a callback relayed from another thread.
 */
void Window::SignalVSync(
    std::optional<std::uint64_t>     sequence,
    std::optional<std::uint64_t>     nativeTimeUs,
    std::optional<Clock::time_point> posted) noexcept {
    if (waiting_for_vsync_) {
        waiting_for_vsync_ = false;
        vsync_ready_       = true;
        tick_time_         = display_clock_.Sample(nativeTimeUs, posted ? *posted : Clock::now());
        if (observed_tick_) {
            observed_tick_->received_       = Clock::now();
            observed_tick_->sequence_       = sequence;
            observed_tick_->native_time_us_ = nativeTimeUs;
            observed_tick_->posted_         = posted;
        }

        /*
         * Keep layout and drawing out of the display callback's dispatch stack.
         */
        ScheduleWork();
    }
}

/**
 * @brief Wake the window to process damage after its native clock becomes unusable.
 */
void Window::DiscardNativeVSync() noexcept {
    ResetVSync();

    /*
     * Keep the paint even when the output can no longer supply a timestamp. This
     * lets time-dependent views settle once without inventing a display callback.
     */
    dirty_ |= std::exchange(vsync_paint_requested_, false);
    const auto cancelled = std::exchange(vsync_callbacks_, {});
    ScheduleWork();
}

/**
 * @brief Default to an unpaced drawable if native subscription is unavailable.
 * @return False because the base has no native subscription.
 */
bool Window::ArmVSync() {
    return false;
}

/**
 * @brief Report the base window's lack of a native clock.
 * @return False.
 */
bool Window::HasNativeVSync() const noexcept {
    return false;
}

/**
 * @brief Check for explicit display work, including a frame requested without a callback.
 * @return True when the next tick has a waiting client or an animation paint.
 */
bool Window::HasPendingDisplayCallbacks() const noexcept {
    return vsync_paint_requested_ || !vsync_callbacks_.empty();
}

/**
 * @brief Clear the state of a tick armed for an obsolete native drawable.
 * @param sourceChanged Source changed.
 */
void Window::ResetVSync(bool sourceChanged) noexcept {
    if (sourceChanged) {
        display_clock_.ResetSource();
    }
    waiting_for_vsync_         = false;
    vsync_unavailable_         = false;
    vsync_ready_               = false;
    vsync_callbacks_delivered_ = false;
    observed_tick_.reset();
}

/**
 * @brief Find the deadline for eligible window work.
 * @return Earliest drawable or scheduled view work, or no value while idle.
 */
std::optional<Window::Clock::time_point> Window::GetFrameDeadline() const noexcept {
    if (render_mode_ == RenderMode::EXTERNAL && !render_error_ &&
        (!external_frame_ || waiting_for_vsync_ || vsync_unavailable_)) {
        return {};
    }
    if (render_error_) {
        return Clock::time_point{};
    }
    if (IsClosed() || rendering_ || native_paint_pending_ ||
        (!geometry_dirty_ && waiting_for_vsync_)) {
        return {};
    }

    const bool tickPending =
        HasPendingDisplayCallbacks() && (vsync_ready_ || (!vsync_unavailable_ && HasNativeVSync()));
    if (!dirty_ && !geometry_dirty_ && !tickPending && !scheduled_frame_) {
        return {};
    }

    /*
     * Native events make newly configured or restored drawables eligible again.
     */
    const auto metrics = GetNativeMetrics();
    if (metrics.pixel_width_ <= 0 || metrics.pixel_height_ <= 0) {
        return {};
    }
    return dirty_ || geometry_dirty_ || tickPending ? std::optional{Clock::time_point{}}
                                                    : scheduled_frame_;
}

/**
 * @brief Start a display wait unless a tick is already queued or in flight.
 */
void Window::ArmPendingVSync() {
    if (waiting_for_vsync_ || vsync_ready_ || !HasNativeVSync() || IsClosed()) {
        return;
    }
    waiting_for_vsync_ = true;
    if (frame_submission_callback_) {
        observed_tick_.emplace().requested_ = Clock::now();
    }
    if (!ArmVSync()) {
        /*
         * A new surface may need an initial unpaced buffer before the compositor can tick.
         */
        waiting_for_vsync_ = false;
        vsync_unavailable_ = !dirty_ && !geometry_dirty_;
        observed_tick_.reset();
    }
}

/**
 * @brief Prepare a frame and ask the platform to invoke painting.
 */
void Window::RenderPending() {
    if (auto error = std::exchange(render_error_, {})) {
        std::rethrow_exception(std::move(error));
    }
    if (rendering_) {
        return;
    }
    const auto due = GetFrameDeadline();
    if (!due) {
        return;
    }
    const auto now = Clock::now();
    if (now < *due) {
        return;
    }
    PromoteFrameDeadline(now);

    if (render_mode_ == RenderMode::EXTERNAL) {
        if (!vsync_ready_) {
            waiting_for_vsync_ = true;
            if (!HasNativeVSync() || !ArmVSync()) {
                waiting_for_vsync_ = false;
                vsync_unavailable_ = true;
            }
            return;
        }

        /*
         * Consume the request before calling out; a request inside the handler is for the next
         * tick.
         */
        vsync_ready_    = false;
        dirty_          = false;
        geometry_dirty_ = false;
        rendering_      = true;
        const XOS::Common::ScopeExit finish([this]() noexcept { FinishRendering(); });
        const auto                   handler = external_frame_;
        PrepareExternalFrame();
        (*handler)(tick_time_);
        return;
    }

    /*
     * Geometry must paint immediately, but a stream of geometry events must not
     * starve an explicit animation tick. Never replace an already armed request.
     */
    if (!waiting_for_vsync_ && !vsync_ready_ && HasNativeVSync() &&
        ((!geometry_dirty_ && vsync_) || HasPendingDisplayCallbacks())) {
        ArmPendingVSync();
        if (!geometry_dirty_ && (waiting_for_vsync_ || (!dirty_ && !vsync_ready_))) {
            return;
        }
    }
    if (vsync_ready_ && !dirty_ && !geometry_dirty_ && !vsync_paint_requested_ &&
        !vsync_callbacks_delivered_) {
        /*
         * Win32 and AppKit bitmap windows can turn an invalidation into an exposure. Deliver
         * a clock-only callback first so they never need a native paint merely to run it.
         */
        rendering_ = true;
        const XOS::Common::ScopeExit finish([this]() noexcept { FinishRendering(); });
        vsync_callbacks_delivered_ = true;
        DispatchVSyncCallbacks();
        if (scheduled_frame_) {
            PromoteFrameDeadline(Clock::now());
        }
        if (!dirty_ && !geometry_dirty_) {
            ResetVSync(false);
            return;
        }
        if (IsClosed()) {
            return;
        }
    }
    native_paint_pending_ = true;
    ScheduleNativePaint();
}

/**
 * @brief Deliver a stable batch of callbacks for the current native display tick.
 */
void Window::DispatchVSyncCallbacks() {
    auto       callbacks = std::exchange(vsync_callbacks_, {});
    const auto frameTime = tick_time_;
    for (const auto& callback : callbacks) {
        if (IsClosed()) {
            return;
        }
        callback(frameTime);
    }
}

/**
 * @brief Dispatch tick callbacks and submit drawing when the window requests a frame.
 * @param exposed True when the system requires painting an exposed region.
 * @param resizeFrame Optional handoff for a native client size change.
 */
void Window::PaintFrame(bool exposed, Detail::ResizeFrame* resizeFrame) {
    rendering_                                        = true;
    bool                         publishAccessibility = false;
    const XOS::Common::ScopeExit finishRendering([this, &publishAccessibility]() noexcept {
        frame_display_time_.reset();
        FinishRendering();
        if (publishAccessibility && !IsClosed()) {
            OnAccessibilityTreeChanged();
        }
    });

    /*
     * Complete a prepainted resize without a second client draw or clock tick.
     * A later native size or DPI change supersedes the entire prepared image.
     */
    if (resizeFrame && resizeFrame->surface_) {
        auto prepared = std::exchange(*resizeFrame, {});
        if (prepared.metrics_.MatchesFrame(GetFrameMetrics())) {
            const XOS::Common::ScopeExit finish([&]() noexcept {
                prepared.surface_.reset();
                FinishFrameSurface();
            });
            geometry_dirty_ = false;
            SubmitFrame(
                *prepared.surface_,
                prepared.metrics_,
                prepared.timing_ ? &*prepared.timing_ : nullptr,
                publishAccessibility);
            return;
        }
        prepared.surface_.reset();
        FinishFrameSurface();
        resizeFrame = nullptr;
    }

    /*
     * Clear consumed state before dispatch so receivers can schedule the next frame.
     */
    const bool displayPaced = std::exchange(vsync_ready_, false);
    if (displayPaced) {
        frame_display_time_ = tick_time_;
    }
    const bool callbacksDelivered =
        displayPaced && std::exchange(vsync_callbacks_delivered_, false);
    const bool tickPaint =
        displayPaced && !callbacksDelivered && std::exchange(vsync_paint_requested_, false);
    if (dirty_ || geometry_dirty_ || exposed || tickPaint) {
        scheduled_frame_.reset();
    }
    std::optional<DisplayTick> displayTick;
    if (displayPaced) {
        displayTick = std::exchange(observed_tick_, {});
        if (!callbacksDelivered) {
            DispatchVSyncCallbacks();
        }
    }
    if (scheduled_frame_) {
        /*
         * A deadline can arrive while waiting for this tick, or be requested by its callbacks.
         */
        PromoteFrameDeadline(Clock::now());
    }

    /*
     * Changes from the display callbacks belong to this frame even when damage was
     * already pending. Only invalidations during or after drawing should queue another.
     */
    if (!std::exchange(dirty_, false) && !geometry_dirty_ && !exposed && !tickPaint) {
        return;
    }

    /*
     * Geometry notifications from the tick are part of this snapshot. A later change while
     * acquiring or drawing the surface must still prevent submission of the old geometry.
     */
    const bool resize          = geometry_dirty_;
    const auto region          = std::exchange(pending_region_, std::nullopt);
    const auto retained        = std::exchange(retained_metrics_, std::nullopt);
    geometry_dirty_            = false;
    const auto geometryChanged = geometry_changed_at_;
    const auto metrics         = GetFrameMetrics();
    if (IsClosed() || !metrics.IsDrawable()) {
        return;
    }

    const auto drawStarted =
        frame_submission_callback_ ? std::optional(Clock::now()) : std::nullopt;
    const XOS::Common::ScopeExit finishSurface([this, resizeFrame]() noexcept {
        if (!resizeFrame || !resizeFrame->surface_) {
            FinishFrameSurface();
        }
    });
    const auto                   surface = AcquireFrameSurface(metrics);

    /*
     * Native acquisition can dispatch a geometry change or close before returning its surface.
     */
    if (!surface || geometry_dirty_ || IsClosed()) {
        return;
    }
    if (surface->width() != metrics.pixel_width_ || surface->height() != metrics.pixel_height_) {
        /*
         * A delayed swap-chain resize may return the old backing even when the
         * native client already reports its new size. Never lay out into that surface.
         */
        RequestFrameAt(Clock::now() + std::chrono::milliseconds(8));
        return;
    }

    /*
     * Acquiring a drawable may pump native events without a synchronous resize notification.
     */
    if (!metrics.MatchesFrame(GetFrameMetrics())) {
        RequestGeometryFrame();
        return;
    }
    const auto surfaceReady = drawStarted ? Clock::now() : Clock::time_point{};

    /*
     * Backends consume the same top-down pixels. The view tree works in logical pixels.
     */
    auto&      canvas = *surface->getCanvas();
    const auto full   = SkIRect::MakeWH(metrics.pixel_width_, metrics.pixel_height_);
    paint_bounds_     = full;

    /*
     * Never reuse an exchanged GPU buffer, a newly allocated raster, or a
     * partially presented frame. A native expose can invalidate arbitrary pixels.
     */
    const bool reusable =
        surface == surface_ && !surface->recordingContext() && !surface->recorder();
    if (region && retained && reusable && retained->MatchesFrame(metrics) && !resize && !exposed &&
        !tickPaint && !callbacksDelivered && !dirty_ && !scheduled_frame_) {
        auto local = *region;
        if (!local.intersect(
                SkRect::MakeWH(metrics.GetLogicalWidth(), metrics.GetLogicalHeight()))) {
            local = SkRect::MakeWH(metrics.GetLogicalWidth(), metrics.GetLogicalHeight());
        }
        auto clip = SkRect::MakeLTRB(
                        local.left() * metrics.GetPixelScaleX(),
                        local.top() * metrics.GetPixelScaleY(),
                        local.right() * metrics.GetPixelScaleX(),
                        local.bottom() * metrics.GetPixelScaleY())
                        .roundOut();
        clip.outset(1, 1);
        if (clip.intersect(full)) {
            paint_bounds_ = clip;
        }
    }
    const bool          clipped = paint_bounds_ != full;
    SkAutoCanvasRestore restoreClip(&canvas, clipped);
    if (clipped) {
        canvas.clipIRect(paint_bounds_);
    }
    SkColor base = IsPerPixelTransparent() ? SK_ColorTRANSPARENT : SK_ColorWHITE;
    if (requested_backdrop_ == WindowBackdrop::GLASS) {
        const auto state = GetBackdropState();
        const auto tint =
            !keyboard_focused_ && glass_.inactive_tint_ ? glass_.inactive_tint_ : glass_.tint_;
        const auto solid =
            appearance_.window_background_.value_or(appearance_.dark_ ? 0xff202024 : 0xfffafafa);
        base =
            state.suppressed_ || state.IsFallback()
                ? SkColorSetA(appearance_.increased_contrast_ ? solid : tint.value_or(solid), 255)
                : tint.value_or(SK_ColorTRANSPARENT);
    }
    canvas.clear(base);
    {
        SkAutoCanvasRestore restore(&canvas, true);

        /*
         * An explicit logical viewport must fill the full buffer even after pixel rounding.
         */
        canvas.scale(metrics.GetPixelScaleX(), metrics.GetPixelScaleY());
        if (auto client = client_.lock()) {
            client->Draw(canvas, metrics);
        }
    }
    if (!IsClosed() && !geometry_dirty_) {
        /*
         * Native geometry can change before the corresponding notification is delivered.
         * Reject obsolete pixels even when the physical extent survived a scale change.
         */
        if (!metrics.MatchesFrame(GetFrameMetrics())) {
            RequestGeometryFrame();
            return;
        }

        /*
         * Record timing only for subscribed observers. A prepared frame is not
         * a submission and must not publish accessibility or retained pixels.
         */
        std::optional<FrameSubmission> timing;
        if (drawStarted) {
            const auto backend = surface->recordingContext() || surface->recorder()
                                     ? RenderMode::GPU
                                     : RenderMode::CPU;
            timing             = FrameSubmission{
                metrics,
                *drawStarted,
                Clock::now(),
                            {},
                displayPaced,
                backend,
                surfaceReady,
                            {},
                displayTick,
                geometryChanged,
                paint_bounds_};
        }
        if (resizeFrame) {
            resizeFrame->surface_ = surface;
            resizeFrame->timing_  = std::move(timing);
            return;
        }
        SubmitFrame(*surface, metrics, timing ? &*timing : nullptr, publishAccessibility);
    }
}

/**
 * @brief Publish only frames accepted at the current native geometry.
 * @param surface Borrowed completed drawable.
 * @param metrics Client geometry used by the renderer.
 * @param timing Optional timings from the original draw.
 * @param publishAccessibility Set when observers may read the matching tree.
 */
void Window::SubmitFrame(
    SkSurface&           surface,
    const WindowMetrics& metrics,
    FrameSubmission*     timing,
    bool&                publishAccessibility) {
    /*
     * A driver may dispatch a new configure during submission. Keep newer
     * geometry and accessibility requests pending for the replacement frame.
     */
    const bool accessibilityDue = std::exchange(accessibility_update_pending_, false);
    if (PresentFrameSurface(surface) && !IsClosed()) {
        if (!geometry_dirty_ && !metrics.MatchesFrame(GetFrameMetrics())) {
            RequestGeometryFrame();
        }
        if (!geometry_dirty_) {
            if (&surface == surface_.get() && !surface.recordingContext() && !surface.recorder()) {
                retained_metrics_ = metrics;
            }
            geometry_changed_at_.reset();
            publishAccessibility = accessibilityDue;
            if (const auto callback = frame_submission_callback_; callback && timing) {
                timing->submitted_ = Clock::now();
                (*callback)(*timing);
            }
        }
    }
    if (accessibilityDue && !publishAccessibility) {
        accessibility_update_pending_ = true;
    }
}

/**
 * @brief Allow deferred native retirement or re-arm work after the rendering scope exits.
 */
void Window::FinishRendering() noexcept {
    rendering_ = false;

    /*
     * A nested pump may have consumed the wake while the drawable was still borrowed.
     */
    if (!application_) {
        return;
    }
    if (const auto due = GetFrameDeadline()) {
        application_->ScheduleWork(*due);
    } else if (IsClosed()) {
        ScheduleWork();
    }
}

/**
 * @brief Reuse a backing surface between frames of the same physical size.
 * @param metrics Current drawable size and device scale.
 * @return Shared backing surface for the current frame.
 */
sk_sp<SkSurface> Window::AcquireFrameSurface(WindowMetrics metrics) {
    if (!surface_ || surface_->width() != metrics.pixel_width_ ||
        surface_->height() != metrics.pixel_height_) {
        retained_metrics_.reset();
        surface_ = CreateSurface(metrics.pixel_width_, metrics.pixel_height_);
    }
    return surface_;
}

/**
 * @brief Forward completed CPU pixels to backends with a native bitmap presentation path.
 * @param surface Completed Skia frame.
 * @return True when the native bitmap consumer accepted the frame.
 */
bool Window::PresentFrameSurface(SkSurface& surface) {
    /*
     * Bitmap-only transports select a raster surface before drawing.
     */
    if (surface.recordingContext() || surface.recorder()) {
        return false;
    }
    SkPixmap pixels;
    return surface.peekPixels(&pixels) && Present(pixels);
}

/**
 * @brief Leave CPU painting with no bound native drawing context.
 */
void Window::FinishFrameSurface() noexcept {
}

/**
 * @brief Record an installed material or a change in compositor support.
 * @param backdrop Material role accepted by the platform.
 * @param provider Provider for native backdrop.
 */
void Window::SetNativeBackdrop(WindowBackdrop backdrop, WindowBackdropProvider provider) noexcept {
    const bool alpha   = IsPerPixelTransparent();
    backdrop_          = backdrop;
    backdrop_provider_ = backdrop == WindowBackdrop::NONE ? WindowBackdropProvider::NONE : provider;
    if (alpha != IsPerPixelTransparent()) {
        retained_metrics_.reset();
        surface_.reset();
    }
}

/**
 * @brief Allocate a BGRA backing matching the window's alpha requirements.
 * @param width Physical width of the client.
 * @param height Physical height of the client.
 * @return Raster surface, or empty on allocation failure.
 */
sk_sp<SkSurface> Window::CreateSurface(int width, int height) {
    return SkSurfaces::Raster(
        SkImageInfo::Make(
            width,
            height,
            kBGRA_8888_SkColorType,
            IsPerPixelTransparent() ? kPremul_SkAlphaType : kOpaque_SkAlphaType,
            SkColorSpace::MakeSRGB()));
}

/**
 * @brief Replace the optional timing observer for this window.
 * @param callback Receiver for successful frame submissions, or empty to detach.
 */
void Window::SetFrameSubmissionCallback(FrameSubmissionCallback callback) {
    frame_submission_callback_ =
        callback ? std::make_shared<FrameSubmissionCallback>(std::move(callback)) : nullptr;
}

/**
 * @brief Install the observer and deliver its initial appearance.
 * @param callback Receiver for current and future system values.
 */
void Window::SetAppearanceCallback(AppearanceCallback callback) {
    if (IsClosed()) {
        return;
    }
    appearance_callback_ =
        callback ? std::make_shared<AppearanceCallback>(std::move(callback)) : nullptr;
    if (const auto retained = appearance_callback_) {
        (*retained)(appearance_);
    }
}

/**
 * @brief Read the cached native appearance.
 * @return Current desktop preferences.
 */
WindowAppearance Window::GetAppearance() const noexcept {
    return appearance_;
}

/**
 * @brief Drop the client and retire native resources exactly once.
 */
void Window::Release() noexcept {
    closed_      = true;
    application_ = nullptr;
    if (!released_) {
        released_ = true;
        if (const auto client = client_.lock()) {
            client->OnWindowClosing();
        }
        DestroyNative();
    }
    vsync_callbacks_.clear();
    frame_submission_callback_.reset();
    appearance_callback_.reset();
    window_message_handler_.reset();
    pointer_handler_.reset();
    pointer_inside_ = false;
    close_handler_.reset();
    client_.reset();
    close_completion_ = {};
    surface_.reset();
}

}
