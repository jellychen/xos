/**
 * @file window.h
 * @brief Defines the desktop window lifecycle and frame contract.
 */

#ifndef NXR_UI_BACKEND_WINDOW_H
#define NXR_UI_BACKEND_WINDOW_H

#include "accessibility-hit.h"
#include "accessibility-node.h"
#include "accessibility-text-line.h"
#include "clipboard.h"
#include "cursor.h"
#include "display-clock.h"
#include "frame-submission.h"
#include "native-web-view.h"
#include "native-drawable.h"
#include "text-input-state.h"
#include "window-appearance.h"
#include "window-backdrop.h"
#include "window-frame-action.h"
#include "file-drop-event.h"
#include "window-message.h"
#include "window-metrics.h"
#include "window-anchor.h"
#include "window-role.h"
#include "pointer-event.h"

#include "include/core/SkPoint.h"
#include "include/core/SkRect.h"
#include "include/core/SkRefCnt.h"

#include <chrono>
#include <exception>
#include <functional>
#include <memory>
#include <optional>
#include <string_view>
#include <vector>

class SkPixmap;
class SkSurface;

namespace XOS::UI {

namespace Detail {
class LinuxAppearance;
struct ResizeFrame;
}

class Element;

class Application;
class ElementHost;
class WindowClient;
class WebView;
struct KeyEvent;
struct PointerEvent;
struct TextInputEvent;
struct ToolPopupPlacement;
struct WindowOptions;

/**
 * @brief Owns a native drawable through an Application.
 * @details Use on the application UI thread. A window can be retained after closing,
 *          at which point it has no native resources.
 */
class Window : public std::enable_shared_from_this<Window> {
public:

    /**
     * @brief Monotonic clock shared by timers and frame callbacks.
     */
    using Clock = std::chrono::steady_clock;

    /**
     * @brief Receives the UI thread's frame time at a display-paced redraw.
     */
    using VSyncCallback = std::function<void(Clock::time_point)>;

    /**
     * @brief Receives the timing of completed native submissions on the UI thread.
     */
    using FrameSubmissionCallback = std::function<void(const FrameSubmission&)>;

    /**
     * @brief Receives the appearance of this window on the UI thread.
     */
    using AppearanceCallback = std::function<void(WindowAppearance)>;

    /**
     * @brief Handles a message on the UI thread. The message is borrowed during the call.
     */
    using WindowMessageHandler = std::function<bool(const WindowMessage&)>;

    /**
     * @brief Release the platform implementation after the native window has closed.
     */
    virtual ~Window();

    /**
     * @brief Install a client which must be owned by the caller.
     * @param client Receiver for drawing and input, or empty to detach.
     */
    void SetClient(std::weak_ptr<WindowClient> client) noexcept;

    /**
     * @brief Set the message handler for this window on the UI thread.
     * @param handler Owned handler, or empty to detach it.
     */
    void SetWindowMessageHandler(WindowMessageHandler handler);

    /**
     * @brief Deliver a message immediately to this window on the UI thread.
     * @param message Borrowed message valid for the entire call, including nested handlers.
     * @return True when the receiver handled the message, false for a closed window or an
     * unhandled message.
     */
    bool SendWindowMessage(const WindowMessage& message);

    /**
     * @brief Queue an owned message for a later turn of the application's UI loop.
     * @param message Value moved into the queue. Delivery is skipped if the window closes.
     * @return True when the application accepted the message for delivery.
     * @pre Call on the application UI thread.
     */
    [[nodiscard]] bool PostWindowMessage(WindowMessage message);

    /**
     * @brief Pick the frontmost component in the current client layout on the UI thread.
     * @param position Logical pixels from the top-left of this window's client area.
     * @return Shared deepest hit, or empty if the window has no component at that point.
     */
    [[nodiscard]] std::shared_ptr<Element> PickElement(SkPoint position) const;

    /**
     * @brief Query whether a native file drag can be accepted at a client point.
     * @param position Client position in logical pixels.
     * @return True for an enabled target in this unblocked window.
     */
    [[nodiscard]] bool CanDropFiles(SkPoint position) const noexcept;

    /**
     * @brief Deliver native file paths to the current client without opening them.
     * @param event Paths and their logical client position.
     * @return True when an opted-in target receives the drop event.
     */
    bool DispatchFileDrop(FileDropEvent event) noexcept;

    /**
     * @brief Enumerate the controls exposed to the current native accessibility adapter.
     * @return Visible semantic elements in layout order.
     */
    [[nodiscard]] std::vector<std::shared_ptr<Element>> GetAccessibleElements() const;

    /**
     * @brief Locate the semantic element painted at a client point.
     * @param position Logical position measured from the client's top-left corner.
     * @return Accessible element and optional logical row, or an empty hit.
     */
    [[nodiscard]] AccessibilityHit HitTestAccessibility(SkPoint position) const;

    /**
     * @brief Query a control previously exposed to the native adapter.
     * @param element Candidate control borrowed for the query.
     * @return Live properties, or empty for unavailable controls.
     */
    [[nodiscard]] std::optional<AccessibilityNode> GetAccessibilityNode(
        const Element& element) const;

    /**
     * @brief Read a live control with the requested text serialization scope.
     * @param element Candidate control borrowed for the query.
     * @param query Properties needed by the adapter.
     * @return Live properties, or empty for unavailable controls.
     */
    [[nodiscard]] std::optional<AccessibilityNode> QueryAccessibilityNode(
        const Element&     element,
        AccessibilityQuery query) const;

    /**
     * @brief Read a UTF-16 span without serializing the entire editor.
     * @param element Borrowed candidate editor.
     * @param first First UTF-16 code unit to read.
     * @param count UTF-16 length of the requested span.
     * @return Owned text or no value for an invalid range, private or unavailable control.
     */
    [[nodiscard]] std::optional<std::u16string>
    GetAccessibilityTextRange(const Element& element, std::size_t first, std::size_t count) const;

    /**
     * @brief Query visible geometry for a public editor's committed text.
     * @param element Borrowed candidate editor.
     * @param first First UTF-16 code unit in the range.
     * @param count UTF-16 length, or zero for an insertion point.
     * @return Clipped window-local logical bounds when available.
     */
    [[nodiscard]] std::optional<SkRect>
    GetAccessibilityTextBounds(const Element& element, std::size_t first, std::size_t count) const;

    /**
     * @brief Resolve a public text line for a native accessibility client.
     * @param element Borrowed candidate editor.
     * @param query Whether to resolve a line number or a UTF-16 offset.
     * @param position Zero-based value for the requested query.
     * @return Visual line with its committed text range when available.
     */
    [[nodiscard]] std::optional<AccessibilityTextLine> GetAccessibilityTextLine(
        const Element&             element,
        AccessibilityTextLineQuery query,
        std::size_t                position) const;

    /**
     * @brief Forward a selection operation to the live window client.
     * @param element Borrowed candidate editor.
     * @param first First UTF-16 code unit in the selection.
     * @param count UTF-16 selection length.
     * @return True when the client accepted the operation.
     */
    bool SetAccessibilityTextSelection(Element& element, std::size_t first, std::size_t count);

    /**
     * @brief Query a logical row without requesting its visual realization.
     * @param list Owning accessible element.
     * @param row Logical row handle from its list descriptor.
     * @return Live properties, or empty when the row or container is unavailable.
     */
    [[nodiscard]] std::optional<AccessibilityNode> GetAccessibilityRow(
        const Element&     list,
        AccessibilityRowId row) const;

    /**
     * @brief Apply an operation to a validated logical row.
     * @param list Owning accessible element.
     * @param row Logical row handle from its list descriptor.
     * @param action Requested semantic action.
     * @return True when the registered client handles the action.
     */
    bool PerformAccessibilityRowAction(
        Element&            list,
        AccessibilityRowId  row,
        AccessibilityAction action);

    /**
     * @brief Get the registered client's focused semantic control.
     * @return Shared focused element, or empty when it cannot receive input.
     */
    [[nodiscard]] std::shared_ptr<Element> GetAccessibleFocus() const;

    /**
     * @brief Run a native accessibility action through the registered client.
     * @param element Candidate control borrowed for the action.
     * @param action Native accessibility request.
     * @param text UTF-16 replacement for SET_TEXT.
     * @return True when handled by a live control.
     */
    bool PerformAccessibilityAction(
        Element&            element,
        AccessibilityAction action,
        std::u16string_view text = {});

    /**
     * @brief Notify the native adapter after the logical keyboard focus settles.
     */
    void NotifyAccessibilityFocusChanged();

    /**
     * @brief Set an enabled, visible slider to a finite value in [0, 1].
     * @param element Element receiving the operation.
     * @param value Accessibility range value to apply.
     * @return True if the change to accessibility range value was accepted.
     */
    bool SetAccessibilityRangeValue(Element& element, double value);

    /**
     * @brief Change the UTF-8 title of the native window.
     * @param title UTF-8 text consumed during the call.
     */
    void SetTitle(std::string_view title);

    /**
     * @brief Install a native pointer style for the client area.
     * @param cursor Shape or custom image with a native fallback.
     */
    void SetCursor(const Cursor& cursor);

    /**
     * @brief Read the last selected client-area style, including its fallback.
     * @return Borrowed cursor for native pointer entry events.
     */
    [[nodiscard]] const Cursor& GetCursor() const noexcept;

    /**
     * @brief Request a native window operation through the application and modal policies.
     * @param action Window operation to request.
     * @return True when the window accepted or forwarded the request.
     */
    [[nodiscard]] bool PerformFrameAction(WindowFrameAction action);

    /**
     * @brief Persistent caption policy. Modal blocking is applied separately during dispatch.
     * @param action Action to perform.
     * @return True when the requested capability is available.
     */
    [[nodiscard]] bool AllowsFrameAction(WindowFrameAction action) const noexcept;

    /**
     * @brief Whether this window role and its permissions call for a caption button group.
     * @return True when the window has caption buttons.
     */
    [[nodiscard]] bool HasCaptionButtons() const noexcept {
        return caption_buttons_;
    }

    /**
     * @brief Request the largest usable frame according to native window policy.
     * @return True when accepted or sent to the window manager.
     */
    [[nodiscard]] bool Maximize();

    /**
     * @brief Current native zoom state, false on backends without a state query.
     * @return True while the window is maximized.
     */
    [[nodiscard]] virtual bool IsWindowMaximized() const noexcept {
        return false;
    }

    /**
     * @brief Ask the system to minimize this window.
     * @return True when accepted or sent to the window manager.
     */
    [[nodiscard]] bool Minimize();

    /**
     * @brief Recover a minimized window or return a maximized window to normal size.
     * @return True when accepted or sent to the window manager.
     */
    [[nodiscard]] bool Restore();

    /**
     * @brief Raise the window once in its current stacking layer.
     * @details The window manager determines whether the request also transfers focus.
     * @return True when accepted or sent to the window manager.
     */
    [[nodiscard]] bool BringToTop();

    /**
     * @brief Change the persistent stacking policy of a live window.
     * @param enabled True to keep this window above ordinary windows when supported.
     * @return True when accepted or sent to the window manager, or false when unsupported.
     */
    [[nodiscard]] bool SetAlwaysOnTop(bool enabled);

    /**
     * @brief Query client size, pixel scale and refresh rate. During drawing these
     * describe the frame being prepared, including native resize prepaints.
     * @return Metrics with zero size while closed or without a drawable.
     */
    [[nodiscard]] WindowMetrics GetMetrics() const noexcept;

    /**
     * @brief Renderer preference before hardware initialization. See FrameSubmission for actual
     * use.
     * @return The current requested render mode.
     */
    [[nodiscard]] RenderMode GetRequestedRenderMode() const noexcept {
        return render_mode_;
    }

    /**
     * @brief Query the native background material accepted for this window.
     * @return Effective material role, or NONE when no system material was installed.
     * @details The system can flatten the effect to a solid color based on user preferences.
     */
    [[nodiscard]] WindowBackdrop GetBackdrop() const noexcept {
        return backdrop_;
    }

    /**
     * @brief Inspect the requested role, installed provider and client alpha independently.
     * @return The current backdrop state.
     */
    [[nodiscard]] WindowBackdropState GetBackdropState() const noexcept {
        const bool suppressed = requested_backdrop_ == WindowBackdrop::GLASS &&
                                (!glass_.enabled_ || appearance_.increased_contrast_ ||
                                 appearance_.reduced_transparency_);
        return {
            requested_backdrop_,
            backdrop_,
            backdrop_provider_,
            IsPerPixelTransparent(),
            suppressed};
    }

    /**
     * @brief Read the glass options.
     * @return The current glass options.
     */
    [[nodiscard]] WindowGlassOptions GetGlassOptions() const noexcept {
        return glass_;
    }

    /**
     * @brief Retain the native material and surface while switching client opacity.
     * @param options Configuration for this request.
     * @return True if the change to glass options was accepted.
     */
    bool SetGlassOptions(WindowGlassOptions options) noexcept {
        if (requested_backdrop_ != WindowBackdrop::GLASS || IsClosed()) {
            return false;
        }
        if (glass_ != options) {
            glass_ = options;
            RequestFrame();
        }
        return true;
    }

    /**
     * @brief Refresh native input-method focus, surrounding text and candidate position.
     */
    void UpdateTextInput();

    /**
     * @brief Publish plain text to the system clipboard.
     * @param text Nonempty UTF-16 text without embedded NULs.
     * @return True if the native system accepted the clipboard contents.
     */
    [[nodiscard]] bool SetClipboardText(std::u16string_view text);

    /**
     * @brief Read text from the system clipboard.
     * @param callback Completion called on the UI thread, possibly before this call returns.
     * @return True when accepted. Closing the requesting window cancels delivery.
     */
    [[nodiscard]] bool RequestClipboardText(ClipboardTextCallback callback);

    /**
     * @brief Report whether the window already has a live drawing and input client.
     * @return True while a client is registered and still owned.
     */
    [[nodiscard]] bool HasClient() const noexcept;

    /**
     * @brief Queue a coalesced redraw.
     */
    void RequestFrame() noexcept;

    /**
     * @brief Release idle tile caches on the UI thread without requesting a repaint.
     */
    void ReleaseTileCaches() noexcept;

    /**
     * @brief Invalidate a bounded client region, in logical coordinates. Unknown damage wins.
     * @param damage Region requiring a repaint.
     */
    void RequestFrameRegion(SkRect damage) noexcept;

    /**
     * @brief Observe frames accepted or queued by the backend.
     * @param callback Receiver for future submissions, or empty to stop observing.
     */
    void SetFrameSubmissionCallback(FrameSubmissionCallback callback);

    /**
     * @brief Observe system appearance, receiving the current value immediately.
     * @param callback Receiver for current and future changes, or empty to stop observing.
     */
    void SetAppearanceCallback(AppearanceCallback callback);

    /**
     * @brief Read the current native system preferences for this window.
     * @return Current desktop appearance.
     */
    [[nodiscard]] WindowAppearance GetAppearance() const noexcept;

    /**
     * @brief Bounds of visible system buttons in client points, empty on client-drawn frames.
     * @return Bounds reserved for the native window controls.
     */
    [[nodiscard]] virtual SkRect GetTitleBarButtonsBounds() const noexcept {
        return SkRect::MakeEmpty();
    }

    /**
     * @brief Query whether the native window has keyboard focus.
     * @return True while the native platform directs keyboard input to this window.
     */
    [[nodiscard]] bool HasNativeKeyboardFocus() const noexcept;

    /**
     * @brief Hand a custom title-bar press to the system window move loop.
     * @details Call synchronously from a primary pointer-down handler.
     * @return True if this press was handed to the native window system.
     */
    [[nodiscard]] bool BeginMove();

    /**
     * @brief Check whether an owner-modal window currently blocks this window's input.
     * @return True while this window is outside the active modal branch.
     */
    [[nodiscard]] bool IsInputBlocked() const noexcept;

    /**
     * @brief Check whether this window was created to block input in its owner.
     * @return True for an owner-modal window, including a nested modal window.
     */
    [[nodiscard]] bool IsModal() const noexcept;

    /**
     * @brief Inspect the desktop role resolved at window creation.
     * @return Logical role even on desktops without window-list control.
     */
    [[nodiscard]] WindowRole GetRole() const noexcept {
        return role_;
    }

    /**
     * @brief Return the live owner of this native window.
     * @return Shared owner or null for an independent or closed window.
     */
    [[nodiscard]] std::shared_ptr<Window> GetOwner() const noexcept;

    /**
     * @brief Report whether the window has a native display clock.
     * @return True when the backend supports native display notifications for this window.
     */
    [[nodiscard]] bool HasVSync() const noexcept;

    /**
     * @brief Queue an independent, one-shot native display callback.
     * @param callback Receiver for a monotonic UI-thread timestamp immediately before drawing.
     * @return True if accepted. Delivery can pause while the window is not drawable.
     * @details An unusable native clock can cancel an accepted callback.
     */
    [[nodiscard]] bool RequestVSync(VSyncCallback callback);

    /**
     * @brief Request one coalesced animation paint at the next native display tick.
     * @return True if the operation succeeds.
     */
    [[nodiscard]] bool RequestAnimationFrame();

    /**
     * @brief Monotonic tick driving this paint, empty for exposure and unpaced paints.
     * @return The matching value, or no value if unavailable.
     */
    [[nodiscard]] std::optional<Clock::time_point> GetFrameDisplayTime() const noexcept {
        return frame_display_time_;
    }

    /**
     * @brief Queue a one-shot native display callback without forcing a redraw.
     * @param callback Receiver for the monotonic UI-thread timestamp.
     * @return True if accepted. Changes made by the callback can still draw on this tick.
     * @details An unusable native clock can cancel an accepted callback.
     */
    [[nodiscard]] bool RequestDisplayTick(VSyncCallback callback);

    /**
     * @brief Enable or disable pacing for ordinary invalidations.
     * @param enabled True to pace drawing to the current output. RequestVSync always paces.
     */
    void SetVSyncEnabled(bool enabled) noexcept;

    /**
     * @brief Report the ordinary redraw pacing preference.
     * @return True when ordinary invalidations are display paced.
     */
    [[nodiscard]] bool IsVSyncEnabled() const noexcept;

    /**
     * @brief Register a decision callback for native or user-initiated close requests.
     * @param handler Return true to allow closure. An empty callback restores the default.
     */
    void SetCloseHandler(std::function<bool()> handler);

    /**
     * @brief Request closure through the window's user close policy.
     * @return True when the window is closed or scheduled for closure.
     */
    [[nodiscard]] bool RequestClose();

    /**
     * @brief Mark this window closed. The event loop releases its native resources.
     */
    void Close() noexcept;

    /**
     * @brief Report whether this window has been closed.
     * @return True once close has been requested.
     */
    [[nodiscard]] bool IsClosed() const noexcept;

    /**
     * @brief Set the tick-driven producer for an EXTERNAL window; an empty handler detaches it.
     * @param callback Handler for subsequent notifications.
     */
    void SetExternalFrameHandler(VSyncCallback callback);

    /**
     * @brief Borrow the drawable and its current output. A closed window returns an empty record.
     * @return The current external drawable.
     */
    [[nodiscard]] virtual NativeDrawable GetExternalDrawable() const noexcept {
        return {};
    }

    /**
     * @brief Changes only on geometry or output notifications, so animation need not enumerate
     * screens.
     * @return The current placement revision.
     */
    [[nodiscard]] std::uint64_t GetPlacementRevision() const noexcept {
        return placement_revision_;
    }

    /**
     * @brief Ask a renderer-owned window to recheck bounds and its selected output at the next
     * tick.
     */
    void NotifyDesktopPlacementChanged() noexcept;

    /**
     * @brief Request logical client dimensions, returning false for an unsupported request.
     * @param width Horizontal extent in the target coordinate space.
     * @param height Vertical extent in the target coordinate space.
     * @return True if the change to client size was accepted.
     */
    virtual bool SetClientSize(int width, int height) {
        return false;
    }

    /**
     * @brief Request work-area placement. A compositor may deny absolute positioning.
     * @param anchor Reference point or element for positioning.
     * @return True if the operation succeeds.
     */
    [[nodiscard]] bool Place(WindowAnchor anchor) {
        return !IsClosed() && !IsInputBlocked() && !anchored_popup_ &&
               static_cast<unsigned>(anchor) <= 8 && PlaceNative(anchor);
    }

    /**
     * @brief Check whether the window is focusable.
     * @return True if the window may receive focus.
     */
    [[nodiscard]] bool IsFocusable() const noexcept {
        return focusable_;
    }

    /**
     * @brief Check whether the window is pointer inside.
     * @return True while the pointer is over the window.
     */
    [[nodiscard]] bool IsPointerInside() const noexcept {
        return pointer_inside_;
    }

    /**
     * @brief Pointer transition relative to the client area.
     */
    enum class PointerPhase {
        /**
         * @brief Enter pointer phase reported by the window.
         */
        ENTER,

        /**
         * @brief Leave pointer phase reported by the window.
         */
        LEAVE,

        /**
         * @brief Input pointer phase reported by the window.
         */
        INPUT
    };
    using PointerHandler = std::function<void(PointerPhase, const PointerEvent&)>;

    /**
     * @brief Observe client-area boundary changes and input without replacing the view host.
     * @param handler Callback to register for the requested operation.
     */
    void SetPointerHandler(PointerHandler handler);

    /**
     * @brief Request a top-left desktop position in the coordinate system of GetScreens().
     * @param x Horizontal coordinate.
     * @param y Vertical coordinate.
     * @return True if the change to desktop position was accepted.
     */
    virtual bool SetDesktopPosition(int x, int y) {
        return false;
    }

    /**
     * @brief Lifecycle of a compositor-routed drag between windows of one application.
     */
    enum class SurfaceDragPhase {
        /**
         * @brief Pointer motion or exit, with a null receiver outside this application.
         */
        PREVIEW,

        /**
         * @brief Physical release, including a drop outside the application's windows.
         */
        DROP,

        /**
         * @brief Lost seat or aborted drag.
         */
        CANCEL
    };

    /**
     * @brief Observe a local target and its surface coordinates without exporting document data.
     */
    using SurfaceDragHandler =
        std::function<void(SurfaceDragPhase, std::weak_ptr<Window>, SkPoint)>;

    /**
     * @brief Check whether a compositor can move a toplevel during a local drag.
     * @return False for desktop-coordinate backends and unsupported compositors.
     */
    [[nodiscard]] virtual bool SupportsSurfaceDrag() const noexcept {
        return false;
    }

    /**
     * @brief Give a captured press to a compositor that owns desktop placement.
     * @param moving Toplevel to carry or null for a local transfer without a moving window.
     * @param grip Offset from its top left in surface points.
     * @param handler UI-thread callback receiving preview and one terminal event.
     * @return Whether the compositor took over the drag.
     */
    [[nodiscard]] virtual bool
    BeginSurfaceDrag(Window* moving, SkPoint grip, SurfaceDragHandler handler) {
        return false;
    }

    /**
     * @brief Client bounds in native desktop units, absent on positionless compositors.
     * @return Client rectangle in desktop coordinates.
     */
    [[nodiscard]] virtual std::optional<SkRect> GetDesktopClientBounds() const {
        return std::nullopt;
    }

protected:

    /**
     * @brief Apply a window anchor using the platform work area.
     * @return True if the operation succeeds.
     */
    virtual bool PlaceNative(WindowAnchor) {
        return false;
    }

    /**
     * @brief Check if the current client tracks desktop coordinates during a move.
     * @return True if the operation succeeds.
     */
    [[nodiscard]] bool NeedsPaintOnWindowMove() const noexcept;

    /**
     * @brief Query whether the client surface must preserve per-pixel alpha.
     * @return True for a configured transparent window.
     */
    [[nodiscard]] bool IsPerPixelTransparent() const noexcept {
        return transparent_ || backdrop_ != WindowBackdrop::NONE;
    }

    /**
     * @brief Request alpha after probing native frame support, before creating any surfaces.
     */
    void RequireClientAlpha() noexcept {
        transparent_ = true;
    }

    /**
     * @brief Record an installed material or a change in compositor support.
     * @param backdrop Material role accepted by the platform.
     * @param provider Provider for native backdrop.
     */
    void SetNativeBackdrop(
        WindowBackdrop         backdrop,
        WindowBackdropProvider provider = WindowBackdropProvider::NONE) noexcept;

    /**
     * @brief Initialize the shared state before constructing the native window.
     * @param options Window properties.
     * @param transparentPopup True if the backend can composite popup alpha without a layered
     * top-level role.
     */
    explicit Window(const WindowOptions& options, bool transparentPopup = false);

    /**
     * @brief Receive a message sent directly to this window, even while native input is blocked.
     * @param message Borrowed message valid during this handler call.
     * @return True when the message was handled. The default calls the registered handler.
     */
    virtual bool OnRecvMessage(const WindowMessage& message);

    /**
     * @brief Check whether the backend can present nonactivating tool popups.
     * @return False by default for backends without an anchored popup role.
     */
    [[nodiscard]] virtual bool SupportsNativeToolPopup() const noexcept;

    /**
     * @brief Place an already-created native tool window.
     * @param owner Parent window supplying client-to-screen coordinates.
     * @param placement Anchor and preferred size.
     * @return True if the system accepted the position.
     */
    virtual bool PositionNativeToolPopup(Window& owner, const ToolPopupPlacement& placement);

    /**
     * @brief Retire any live popup role before a replacement can be opened.
     */
    virtual void DismissNativeToolPopup() noexcept;

    /**
     * @brief Deliver native input to the live window client.
     * @param event Translated input in logical pixels.
     */
    void DispatchPointer(PointerEvent event);

    /**
     * @brief Route a middle or right button transition to an opted-in target.
     * @param event Button transition in logical client coordinates.
     * @return False to preserve normal platform menu handling.
     */
    bool DispatchAuxiliaryButton(PointerEvent event);

    /**
     * @brief Check for an active right or middle button grab.
     * @return True until release or cancellation.
     */
    [[nodiscard]] bool HasAuxiliaryDrag() const noexcept {
        return auxiliary_drag_.has_value();
    }

    /**
     * @brief Notify the window client that the native pointer left its bounds.
     */
    void DispatchPointerLeave();

    /**
     * @brief Apply a cursor change using the native pointer system.
     * @param cursor Client-area style to install.
     */
    virtual void SetNativeCursor(const Cursor& cursor);

    /**
     * @brief Request a native sizing, visibility or stacking operation.
     * @param action Portable frame action other than close.
     * @return True when handled by the platform.
     */
    virtual bool PerformNativeFrameAction(WindowFrameAction action);

    /**
     * @brief Apply persistent ordering through the native window manager.
     * @param enabled True to request the elevated stacking level.
     * @return True when the platform accepted or sent the request.
     */
    virtual bool SetNativeAlwaysOnTop(bool enabled);

    /**
     * @brief Dispatch a translated editing command or composition event.
     * @param event Borrowed text input event.
     * @return True if consumed by the registered client.
     */
    bool DispatchTextInput(const TextInputEvent& event);

    /**
     * @brief Offer a native key to the current scene client.
     * @param event Borrowed key data.
     * @return True when the client consumed the key.
     */
    bool DispatchKeyInput(const KeyEvent& event);

    /**
     * @brief Retire the client's composition before dismissing the platform input context.
     */
    void CancelTextComposition() noexcept;

    /**
     * @brief Inspect the focused editor for the platform's input method.
     * @param query Requested text and candidate geometry.
     * @return Current client snapshot.
     */
    [[nodiscard]] TextInputState QueryTextInput(TextInputQuery query = TextInputQuery::FULL) const;

    /**
     * @brief Choose the context needed for unsolicited native input updates.
     * @return Parts of the editor state used by UpdateNativeTextInput.
     */
    [[nodiscard]] virtual TextInputQuery GetTextInputUpdateQuery() const noexcept;

    /**
     * @brief Update the host's native input-method context.
     * @param state Current selection, caret and input purpose.
     */
    virtual void UpdateNativeTextInput(const TextInputState& state);

    /**
     * @brief Publish a platform accessibility focus notification if supported.
     */
    virtual void OnAccessibilityFocusChanged();

    /**
     * @brief Publish a coalesced native update after the changed scene is submitted.
     */
    virtual void OnAccessibilityTreeChanged() noexcept;

    /**
     * @brief Write validated plain text to the native clipboard.
     * @param text Borrowed UTF-16 code units.
     * @return True if the native write was accepted.
     */
    virtual bool SetNativeClipboardText(std::u16string_view text);

    /**
     * @brief Start a native read of plain clipboard text.
     * @param callback Owned completion to invoke for an accepted request.
     * @return True if accepted for completion.
     */
    virtual bool RequestNativeClipboardText(ClipboardTextCallback callback);

    /**
     * @brief Release the current display-paced frame after a native display callback.
     * @param sequence Native refresh counter when available.
     * @param nativeTimeUs Event timestamp in the display server's clock domain when available.
     * @param posted Local enqueue time for a callback relayed from another thread.
     */
    void SignalVSync(
        std::optional<std::uint64_t>     sequence     = {},
        std::optional<std::uint64_t>     nativeTimeUs = {},
        std::optional<Clock::time_point> posted       = {}) noexcept;

    /**
     * @brief Discard an unusable native clock's pending callbacks and release pending damage.
     * @pre The backend reports the clock as unavailable until it can be armed again.
     */
    void DiscardNativeVSync() noexcept;

    /**
     * @brief Schedule layout and paint for a changed native client size or scale.
     * @details Geometry updates are eligible even while waiting for a native display tick.
     */
    void RequestGeometryFrame() noexcept;

    /**
     * @brief Retry an existing geometry update after its native drawable becomes writable.
     */
    void RetryGeometryFrame() noexcept;

    /**
     * @brief Request painting once the frame has a native tick or updated geometry.
     * @details Backends with a native paint callback override this to invalidate the drawable.
     */
    virtual void ScheduleNativePaint();

    /**
     * @brief Consume a scheduled frame from an operating-system paint or display callback.
     * @param exposed True when the operating system requests pixels for exposed content.
     * @param resizeFrame Optional handoff for a native client size change.
     */
    void PaintFromNativeCallback(
        bool                 exposed     = false,
        Detail::ResizeFrame* resizeFrame = nullptr) noexcept;

    /**
     * @brief Create the browser adapter for this window, if the platform supports it.
     * @param ready Initialization completion on the UI thread.
     * @return Native browser, or null if this window cannot host one.
     */
    [[nodiscard]] virtual std::shared_ptr<Detail::NativeWebView> CreateNativeWebView(
        Detail::NativeWebView::ReadyCallback ready);

    /**
     * @brief Record whether the native window receives keyboard input.
     * @param focused True when the platform gives this window keyboard focus.
     */
    void SetNativeKeyboardFocus(bool focused) noexcept;

    /**
     * @brief Update appearance from a platform notification, deferring errors to the UI loop.
     * @param appearance Current native appearance preferences.
     */
    void SetNativeAppearance(WindowAppearance appearance) noexcept;

    /**
     * @brief Publish the negotiated title-bar ownership for a decorated toplevel.
     * @param required True when the system leaves the title bar to the client.
     */
    void SetClientTitleBarRequired(bool required) noexcept;

    /**
     * @brief Apply a title to a live native window.
     * @param title Borrowed UTF-8 title.
     */
    virtual void SetNativeTitle(std::string_view title) = 0;

    /**
     * @brief Begin interactive movement using the native primary-button event.
     * @return True if the requested move was handed to the host.
     */
    virtual bool BeginNativeMove();

    /**
     * @brief Apply a change in input availability to the native window.
     * @param blocked True when a modal window owns this branch's input.
     */
    virtual void UpdateNativeInputBlocked(bool blocked);

    /**
     * @brief Report current native client dimensions and display properties.
     * @return Current metrics, with zero size while drawing is unavailable.
     */
    [[nodiscard]] virtual WindowMetrics GetNativeMetrics() const noexcept = 0;

    /**
     * @brief Subscribe the window to its next native display tick.
     * @return True if a native tick was requested. False if there is no native tick source.
     */
    virtual bool ArmVSync();

    /**
     * @brief Start a display wait unless a tick is already queued or in flight.
     */
    void ArmPendingVSync();

    /**
     * @brief Stage native buffer state only when an external producer has a display tick.
     */
    virtual void PrepareExternalFrame() noexcept {
    }

    /**
     * @brief Target of the next paint, which may precede native window placement.
     * @return The current frame metrics.
     */
    [[nodiscard]] virtual WindowMetrics GetFrameMetrics() const noexcept {
        return GetNativeMetrics();
    }

    /**
     * @brief Report whether this backend can subscribe to native display ticks.
     * @return True if native VSync is available.
     */
    [[nodiscard]] virtual bool HasNativeVSync() const noexcept;

    /**
     * @brief Check whether callers are waiting for an explicit native display callback.
     * @return True when the next arm must target a tick at or after the explicit request.
     */
    [[nodiscard]] bool HasPendingDisplayCallbacks() const noexcept;

    /**
     * @brief Distinguish scheduled work from a spontaneous native paint.
     * @return True after application dispatch has requested a platform paint.
     */
    [[nodiscard]] bool HasPendingNativePaint() const noexcept {
        return native_paint_pending_;
    }

    /**
     * @brief A subsequent display tick will need pixels even without additional damage.
     * @return True when the window has pending display paint.
     */
    [[nodiscard]] bool HasPendingDisplayPaint() const noexcept {
        return vsync_paint_requested_;
    }

    /**
     * @brief Drop an armed wait after the native drawable changes visibility or configuration.
     * @param sourceChanged Source changed.
     */
    void ResetVSync(bool sourceChanged = true) noexcept;

    /**
     * @brief Allocate the raster backing for a new native client size.
     * @param width Client width in physical pixels.
     * @param height Client height in physical pixels.
     * @return Top-down BGRA surface, or empty on allocation failure.
     */
    [[nodiscard]] virtual sk_sp<SkSurface> CreateSurface(int width, int height);

    /**
     * @brief Acquire a drawable for one native paint pass.
     * @param metrics Current physical size and display scale.
     * @return Surface for this frame, or empty when the native drawable is unavailable.
     */
    [[nodiscard]] virtual sk_sp<SkSurface> AcquireFrameSurface(WindowMetrics metrics);

    /**
     * @brief Submit the completed Skia surface through the native backend.
     * @param surface Drawable returned by AcquireFrameSurface for this paint pass.
     * @return True when accepted by the platform.
     */
    [[nodiscard]] virtual bool PresentFrameSurface(SkSurface& surface);

    /**
     * @brief Determine the device-pixel rectangle covered by the frame.
     * @return Rectangle in device pixels.
     */
    [[nodiscard]] const SkIRect& PaintBounds() const noexcept {
        return paint_bounds_;
    }

    /**
     * @brief End the native drawing scope, including after an aborted frame.
     */
    virtual void FinishFrameSurface() noexcept;

    /**
     * @brief Send completed pixels to the native drawable.
     * @param pixels Borrowed top-down BGRA pixels, valid until the call returns.
     * @return True when the platform accepted or queued the frame.
     */
    [[nodiscard]] virtual bool Present(const SkPixmap& pixels) = 0;

    /**
     * @brief Tear down native resources on the UI thread.
     */
    virtual void DestroyNative() noexcept = 0;

private:

    friend class Application;
    friend class ElementHost;
    friend class WebView;
    friend class Detail::LinuxAppearance;

    /**
     * @brief Queue an accessibility update for the next successfully submitted scene.
     */
    void MarkAccessibilityTreeChanged() noexcept;

    /**
     * @brief Wake the frame scheduler at the earliest requested view deadline.
     * @param due Monotonic deadline. A fresh draw recomputes outstanding requests.
     */
    void RequestFrameAt(Clock::time_point due) noexcept;

    /**
     * @brief Turn an elapsed view deadline into damage for the current eligible frame.
     * @param now Monotonic time at frame preparation or after the display callbacks.
     */
    void PromoteFrameDeadline(Clock::time_point now) noexcept;

    /**
     * @brief Reconcile native input and cancel any primary gesture when becoming blocked.
     */
    void UpdateModalInput();

    /**
     * @brief Compute how long the event loop may sleep before this window needs work.
     * @return Earliest work time, or no value while idle.
     */
    [[nodiscard]] std::optional<Clock::time_point> GetFrameDeadline() const noexcept;

    /**
     * @brief Process a pending frame if the drawable and frame clock are ready.
     */
    void RenderPending();

    /**
     * @brief Consume an eligible frame if the drawable is ready.
     * @param exposed True when exposure calls for an immediate frame.
     * @param resizeFrame Optional handoff for a native client size change.
     */
    void PaintNativeFrame(bool exposed, Detail::ResizeFrame* resizeFrame = nullptr);

    /**
     * @brief Run frame callbacks and draw only when the native surface has requested work.
     * @param exposed True when the operating system needs the exposed pixels.
     * @param resizeFrame Optional handoff for a native client size change.
     */
    void PaintFrame(bool exposed, Detail::ResizeFrame* resizeFrame);

    /**
     * @brief Present a completed frame against verified client geometry.
     * @param surface Borrowed drawable for this frame.
     * @param metrics Geometry used when drawing.
     * @param timing Optional observer data to finish after actual submission.
     * @param publishAccessibility Set when the current view tree may be published.
     */
    void SubmitFrame(
        SkSurface&           surface,
        const WindowMetrics& metrics,
        FrameSubmission*     timing,
        bool&                publishAccessibility);

    /**
     * @brief End the active frame or display callback before allowing native retirement.
     */
    void FinishRendering() noexcept;

    /**
     * @brief Queue a one-shot native display callback with its painting requirement.
     * @param callback Receiver for the next tick.
     * @param repaint True when the callback must be followed by a draw.
     * @return True if the window accepted the callback.
     */
    [[nodiscard]] bool QueueDisplayTick(VSyncCallback callback, bool repaint);

    /**
     * @brief Deliver the callbacks already associated with the current native tick.
     */
    void DispatchVSyncCallbacks();

    /**
     * @brief Release the client and native drawable exactly once.
     */
    void Release() noexcept;

    /**
     * @brief Ask the owning application to dispatch newly available window work.
     */
    void ScheduleWork() noexcept;

    /**
     * @brief Owning application, borrowed until the window releases its native resources.
     */
    Application* application_ = nullptr;

    /**
     * @brief Renderer inherited by transient windows opened from this window.
     */
    RenderMode render_mode_;

    /**
     * @brief Earliest time-dependent invalidation requested by the last draw.
     */
    std::optional<Clock::time_point> scheduled_frame_;

    /**
     * @brief Native keyboard focus. Hosts without native focus events start active.
     */
    bool keyboard_focused_ = true;

    /**
     * @brief Whether activation may transfer keyboard focus to the window.
     */
    bool focusable_ = true;

    /**
     * @brief Whether placement is relative to the popup anchor.
     */
    bool anchored_popup_ = false;

    /**
     * @brief Whether the last pointer position was inside the client area.
     */
    bool pointer_inside_ = false;
#if defined(__linux__)
    /**
     * @brief Press retained for native drag detection.
     */
    Clock::time_point last_drag_press_{};

    /**
     * @brief Most recent position during a native move gesture.
     */
    SkPoint last_drag_point_{};
#endif
    /**
     * @brief Last reported pointer position used when synthesizing boundary events.
     */
    PointerEvent last_pointer_{PointerEvent::Type::MOVE};

    /**
     * @brief Listener receiving pointer entry, movement and exit events.
     */
    std::shared_ptr<PointerHandler> pointer_handler_;

    /**
     * @brief Forward a pointer phase to the current window observer.
     * @param phase Entry, leave or input notification.
     * @param event Borrowed pointer sample in client coordinates.
     */
    void NotifyPointerHandler(PointerPhase phase, const PointerEvent& event);

    /**
     * @brief Whether this window was opened as an owner-modal window.
     */
    bool modal_ = false;

    /**
     * @brief Creation-time role, independent of focus and stacking.
     */
    WindowRole role_ = WindowRole::NORMAL;

    /**
     * @brief Active modal dependent registered by the application.
     */
    std::weak_ptr<Window> modal_child_;

    /**
     * @brief Whether the native backend has been told that modal input is blocked.
     */
    bool native_input_blocked_ = false;

    /**
     * @brief Optional owner retained by the application for the lifetime of this dependent.
     */
    std::weak_ptr<Window> owner_;

    /**
     * @brief Weak client registered for input and drawing.
     */
    std::weak_ptr<WindowClient> client_;

    /**
     * @brief Retains a hosted scene and delivers its optional notification after native teardown.
     */
    std::function<void()> close_completion_;

    /**
     * @brief Last selected cursor, retained while the native pointer remains over the window.
     */
    Cursor cursor_{};

    /**
     * @brief Reusable Skia raster backing in physical pixels.
     */
    sk_sp<SkSurface> surface_;

    /**
     * @brief Damage accumulated before the next frame.
     */
    std::optional<SkRect> pending_region_;

    /**
     * @brief Device-pixel extent of the current paint surface.
     */
    SkIRect paint_bounds_ = SkIRect::MakeEmpty();

    /**
     * @brief Surface dimensions associated with the retained frame.
     */
    std::optional<WindowMetrics> retained_metrics_;

    /**
     * @brief Optional observer retained through its callback invocation.
     */
    std::shared_ptr<FrameSubmissionCallback> frame_submission_callback_;

    /**
     * @brief Current system appearance of this window.
     */
    WindowAppearance appearance_;

    /**
     * @brief Title-bar ownership, kept independently of desktop color updates.
     */
    bool client_title_bar_required_ = false;

    /**
     * @brief Optional receiver for changes to the system appearance.
     */
    std::shared_ptr<AppearanceCallback> appearance_callback_;

    /**
     * @brief Optional application handler retained while dispatching a window message.
     */
    std::shared_ptr<WindowMessageHandler> window_message_handler_;

    /**
     * @brief Timing of an observed display tick from subscription to consumption.
     */
    std::optional<DisplayTick> observed_tick_;

    /**
     * @brief Converts the active display clock to process time for animation sampling.
     */
    Detail::DisplayClock display_clock_;

    /**
     * @brief Monotonic time of the signaled tick, shared by its callbacks and paint.
     */
    Clock::time_point tick_time_{};

    /**
     * @brief Retained during dispatch so a producer may close or detach itself safely.
     */
    std::shared_ptr<VSyncCallback> external_frame_;

    /**
     * @brief Revision of desktop position, size or output assignment.
     */
    std::uint64_t placement_revision_ = 1;

    /**
     * @brief Set only within paint dispatch for a display-paced frame.
     */
    std::optional<Clock::time_point> frame_display_time_;

    /**
     * @brief Most recent observed native geometry change that has yet to be submitted.
     */
    std::optional<Clock::time_point> geometry_changed_at_;

    /**
     * @brief One-shot callbacks awaiting the next native display tick.
     */
    std::vector<VSyncCallback> vsync_callbacks_;

    /**
     * @brief Whether an animation frame or display callback requests paint on the next tick.
     */
    bool vsync_paint_requested_ = false;

    /**
     * @brief Whether a ready tick already delivered its callbacks before a native paint.
     */
    bool vsync_callbacks_delivered_ = false;

    /**
     * @brief True when a native display tick is outstanding.
     */
    bool waiting_for_vsync_ = false;

    /**
     * @brief True after a native subscription fails until a redraw or another request can retry.
     */
    bool vsync_unavailable_ = false;

    /**
     * @brief True between delivery of a native tick and rendering its frame.
     */
    bool vsync_ready_ = false;

    /**
     * @brief True when client content or a platform paint invalidates the drawable.
     */
    bool dirty_ = true;

    /**
     * @brief Whether accessibility clients still need notification of a committed change.
     */
    bool accessibility_update_pending_ = false;

    /**
     * @brief A native client geometry change is waiting for layout and presentation.
     */
    bool geometry_dirty_ = false;

    /**
     * @brief True while a ready frame is waiting for the platform to invoke its paint callback.
     */
    bool native_paint_pending_ = false;

    /**
     * @brief Exception caught inside a platform paint callback awaiting C++ dispatch.
     */
    std::exception_ptr render_error_;

    /**
     * @brief True while a scheduled frame is dispatching callbacks or drawing.
     */
    bool rendering_ = false;

    /**
     * @brief User preference for pacing ordinary invalidations.
     */
    bool vsync_ = true;

    /**
     * @brief True when the application permits interactive window movement.
     */
    bool draggable_ = true;

    /**
     * @brief True during a primary-button press that is still available to start a native move.
     */
    bool move_press_ = false;

    /**
     * @brief Pair auxiliary releases with the native button that began the drag.
     */
    std::optional<PointerEvent::Button> auxiliary_drag_;

    /**
     * @brief Application callback which may veto a user-initiated close.
     */
    std::shared_ptr<std::function<bool()>> close_handler_;

    /**
     * @brief Whether the application allows user-initiated close requests.
     */
    bool closable_ = true;

    /**
     * @brief Whether native and custom title bars permit minimization.
     */
    bool minimizable_ = true;

    /**
     * @brief Whether native and custom title bars permit maximization.
     */
    bool maximizable_ = true;

    /**
     * @brief Layout and interaction state of the client-drawn system controls.
     */
    bool caption_buttons_ = true;

    /**
     * @brief Clear to transparent pixels for a configured per-pixel transparent window.
     */
    bool transparent_ = false;

    /**
     * @brief Native material visible under the premultiplied client surface.
     */
    WindowGlassOptions glass_;

    /**
     * @brief Effective material after platform fallback.
     */
    WindowBackdrop backdrop_ = WindowBackdrop::NONE;

    /**
     * @brief Material requested before checking platform support.
     */
    WindowBackdrop requested_backdrop_ = WindowBackdrop::NONE;

    /**
     * @brief Native mechanism implementing the effective material.
     */
    WindowBackdropProvider backdrop_provider_ = WindowBackdropProvider::NONE;

    /**
     * @brief Guards against a reentrant user close request from the current close handler.
     */
    bool closing_ = false;

    /**
     * @brief True once the window has been requested to close.
     */
    bool closed_ = false;

    /**
     * @brief True after native resources have been destroyed.
     */
    bool released_ = false;
};

}

#endif
