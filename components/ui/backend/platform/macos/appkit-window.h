/**
 * @file appkit-window.h
 * @brief Declares the AppKit top-level window backend.
 */

#ifndef NXR_UI_BACKEND_PLATFORM_MACOS_APPKIT_WINDOW_H
#define NXR_UI_BACKEND_PLATFORM_MACOS_APPKIT_WINDOW_H

#include "../../window.h"
#include "appkit-shared-raster.h"

#import <CoreVideo/CoreVideo.h>

@class NSWindow;
@class NSView;
@class NSCursor;
@class NSScreen;
@class CADisplayLink;

namespace XOS::UI::Detail {

class AppKitRasterRenderer;
class MetalRenderer;

/**
 * @brief Hosts a Skia drawable in a layer-backed AppKit window.
 */
class AppKitWindow final : public Window {
public:

    /**
     * @brief Create an AppKit window and install its view and delegate.
     * @param options Initial window properties.
     */
    explicit AppKitWindow(const WindowOptions& options);

    /**
     * @brief Release any remaining native objects.
     */
    ~AppKitWindow() override;

    /**
     * @brief Measure the native caption controls for client-side layout.
     * @return Bounds reserved for the native window controls.
     */
    [[nodiscard]] SkRect GetTitleBarButtonsBounds() const noexcept override;

    /**
     * @brief Check whether AppKit allocated the native window.
     * @return True when creation succeeded.
     */
    [[nodiscard]] bool IsValid() const noexcept;

    /**
     * @brief Query the current zoom state of the native window.
     * @return True while the window is maximized.
     */
    [[nodiscard]] bool IsWindowMaximized() const noexcept override;

    /**
     * @brief Borrow the AppKit owner for system sheets on the main thread.
     * @return Live native window, or nil after the window is released.
     */
    [[nodiscard]] NSWindow* NativeWindow() const noexcept {
        return window_;
    }

    /**
     * @brief Forward an AppKit event from the native view.
     * @param event Window-local logical input.
     */
    void ForwardPointer(PointerEvent event);

    /**
     * @brief Forget the client hover location after a native leave event.
     */
    void ForwardPointerLeave();

    /**
     * @brief Restore the selected native cursor when AppKit updates tracking rectangles.
     */
    void ApplyCurrentCursor();

    /**
     * @brief Forward text input from the AppKit text-input client.
     * @param event Native event translated to UTF-16.
     * @return True when the client consumed the event or the window discarded stale input.
     */
    bool ForwardTextInput(const TextInputEvent& event);

    /**
     * @brief Offer a native key to the focused component before text interpretation.
     * @param event Physical key and macOS modifier state.
     * @return True if the client handled the key.
     */
    bool ForwardKeyInput(const KeyEvent& event);

    /**
     * @brief Query the current AppKit input context.
     * @param query Requested text and candidate geometry.
     * @return Context for the active Cocoa editor session.
     */
    [[nodiscard]] TextInputState GetEditorState(
        TextInputQuery query = TextInputQuery::SUMMARY) const;

    /**
     * @brief Make the new native client size or backing scale eligible for rendering.
     */
    void OnGeometryChanged() noexcept;

    /**
     * @brief AppKit owns the frame throughout native fullscreen entry, exit and cancellation.
     * @param active Whether this state is currently active.
     */
    void OnFullscreenTransition(bool active) noexcept;

    /**
     * @brief Defer an interactive resize until the latest client frame can be submitted.
     * @param frame Frame supplied for presentation.
     * @return True if the operation succeeds.
     */
    bool QueueLiveFrame(CGRect frame) noexcept;

    /**
     * @brief Flush any remaining placement when native tracking stops.
     */
    void EndLiveResize() noexcept;

    /**
     * @brief Resolve appearance and accent from the AppKit content view.
     */
    void OnAppearanceChanged() noexcept;

    /**
     * @brief Retire the display-scoped clock when the window moves to another screen.
     */
    void OnScreenChanged() noexcept;

    /**
     * @brief Reevaluate the screen placement of any attached dropdown.
     */
    void OnPositionChanged() noexcept;

    /**
     * @brief Forward AppKit key-window changes to the shared window state.
     * @param focused True when the native window becomes key.
     */
    void OnKeyboardFocusChanged(bool focused);

    /**
     * @brief Publish a logical keyboard focus change to AppKit accessibility clients.
     */
    void OnAccessibilityFocusChanged() override;

    /**
     * @brief Announce the committed client area's semantic layout to AppKit.
     */
    void OnAccessibilityTreeChanged() noexcept override;

    /**
     * @brief End the one-shot display subscription and dispatch pending frame work.
     * @param sender AppKit display link, or nil for a Core Video tick.
     * @param nativeTimeSeconds Native target presentation time, or zero when unavailable.
     * @param posted Local enqueue time for a Core Video tick.
     * @param sourceDisplay Core Video output that generated the asynchronous notification.
     */
    void OnDisplayTick(
        CADisplayLink*                   sender,
        double                           nativeTimeSeconds,
        std::optional<Clock::time_point> posted        = {},
        CGDirectDisplayID                sourceDisplay = 0) noexcept;

    /**
     * @brief Draw the current frame in AppKit's layer update callback.
     */
    void OnPaint() noexcept;

    /**
     * @brief Return the exclusive drawable and the window's present display assignment.
     * @return The current external drawable.
     */
    NativeDrawable GetExternalDrawable() const noexcept override;

    /**
     * @brief Set the logical size of a renderer-owned window.
     * @param width Horizontal extent in the target coordinate space.
     * @param height Vertical extent in the target coordinate space.
     * @return True if the change to client size was accepted.
     */
    bool SetClientSize(int width, int height) override;

    /**
     * @brief Move the window in the desktop coordinates exposed by GetScreens().
     * @param x Horizontal coordinate.
     * @param y Vertical coordinate.
     * @return True if the change to desktop position was accepted.
     */
    bool SetDesktopPosition(int x, int y) override;

    /**
     * @brief Read the current client area in desktop coordinates.
     * @return Client rectangle in desktop coordinates.
     */
    [[nodiscard]] std::optional<SkRect> GetDesktopClientBounds() const override;

    /**
     * @brief Apply a window anchor using the platform work area.
     * @param anchor Reference point or element for positioning.
     * @return True if the operation succeeds.
     */
    bool PlaceNative(WindowAnchor anchor) override;

private:

#if !defined(XOS_UI_DISABLE_VIEW_WEB_VIEW)
    /**
     * @brief Install a WebKit view in the AppKit client area.
     * @param ready Initialization result callback.
     * @return Native browser adapter.
     */
    [[nodiscard]] std::shared_ptr<NativeWebView> CreateNativeWebView(
        NativeWebView::ReadyCallback ready) override;
#endif

    /**
     * @brief Resolve a CSS cursor to an AppKit shape or custom image.
     * @param cursor Resolved style and image fallback.
     */
    void SetNativeCursor(const Cursor& cursor) override;

    /**
     * @brief Request a native action from an application-drawn caption button.
     * @param action Minimize, maximize or restore request.
     * @return True when the platform accepted the request.
     */
    bool PerformNativeFrameAction(WindowFrameAction action) override;

    /**
     * @brief Change the native stacking level without activating the window.
     * @param enabled True to use the floating level.
     * @return True when a native window is available.
     */
    bool SetNativeAlwaysOnTop(bool enabled) override;

    /**
     * @brief Reconcile the platform window's native input enablement.
     * @param blocked True while an owned modal window is active.
     */
    void UpdateNativeInputBlocked(bool blocked) override;

    /**
     * @brief Hand the active primary pointer press to the native window manager.
     * @return True when a native window move was submitted.
     */
    bool BeginNativeMove() override;

    /**
     * @brief Publish plain text to the native system clipboard.
     * @param text Borrowed validated UTF-16 text.
     * @return True if the clipboard accepted the text.
     */
    bool SetNativeClipboardText(std::u16string_view text) override;

    /**
     * @brief Obtain plain native clipboard text on the UI thread.
     * @param callback Result callback, called before this method returns.
     * @return True if the read was accepted.
     */
    bool RequestNativeClipboardText(ClipboardTextCallback callback) override;

    /**
     * @brief Update the AppKit candidate window position after editing.
     * @param state Latest editor state.
     */
    void UpdateNativeTextInput(const TextInputState& state) override;

    /**
     * @brief Limit unsolicited Cocoa updates to the current editor session and selection.
     * @return Summary query; Cocoa asks separately for text or geometry when needed.
     */
    [[nodiscard]] TextInputQuery GetTextInputUpdateQuery() const noexcept override;

    /**
     * @brief Update the AppKit title.
     * @param title UTF-8 title.
     */
    void SetNativeTitle(std::string_view title) override;

    /**
     * @brief Read the size in backing pixels and the screen's refresh rate.
     * @return Current drawable metrics.
     */
    [[nodiscard]] WindowMetrics GetNativeMetrics() const noexcept override;

    /**
     * @brief Report availability of AppKit tool-panel menus.
     * @return True for an AppKit window.
     */
    [[nodiscard]] bool SupportsNativeToolPopup() const noexcept override;

    /**
     * @brief Position a borderless nonactivating panel beside an owner-relative anchor.
     * @param owner Window whose content supplies the coordinate system.
     * @param placement Requested anchor geometry and logical extent.
     * @return True when the panel fits the current screen.
     */
    bool PositionNativeToolPopup(Window& owner, const ToolPopupPlacement& placement) override;

    /**
     * @brief Arm the window display link on supported AppKit releases.
     * @return True when the window is registered for its next display tick.
     */
    bool ArmVSync() override;

    /**
     * @brief Invalidate and update the layer-backed AppKit view.
     */
    void ScheduleNativePaint() override;

    /**
     * @brief Report native VSync availability.
     * @return True while this backend can receive display ticks.
     */
    [[nodiscard]] bool HasNativeVSync() const noexcept override;

    /**
     * @brief Acquire a Metal drawable or the configured CPU backing.
     * @param metrics Current physical size and display scale.
     * @return Skia surface using the selected rendering backend.
     */
    [[nodiscard]] sk_sp<SkSurface> AcquireFrameSurface(WindowMetrics metrics) override;

#if defined(NXR_UI_APPKIT_METAL)
    /**
     * @brief Submit the frame using the configured Metal or CPU path.
     * @param surface Completed Skia frame.
     * @return True when the native presentation accepted the frame.
     */
    [[nodiscard]] bool PresentFrameSurface(SkSurface& surface) override;
#endif

    /**
     * @brief Release the acquired frame, including after a superseded paint.
     */
    void FinishFrameSurface() noexcept override;

#if defined(NXR_UI_APPKIT_METAL)
    /**
     * @brief Retire Metal on the next paint after asynchronous submission failure.
     */
    void OnMetalSubmissionFailed() noexcept;
#endif

    /**
     * @brief Reveal the window after its first frame matches the current native geometry.
     * @param metrics Geometry of the frame accepted by the compositor.
     */
    void RevealFirstFrame(WindowMetrics metrics) noexcept;

    /**
     * @brief Allow Metal presentation and error callbacks on the AppKit thread.
     */
    friend class MetalRenderer;

    /**
     * @brief Update Core Animation with color-managed Skia pixels.
     * @param pixels Borrowed raster pixels.
     * @return True when the layer received the rendered contents.
     */
    [[nodiscard]] bool Present(const SkPixmap& pixels) override;

    /**
     * @brief Invalidate the display link and release the NSWindow.
     */
    void DestroyNative() noexcept override;

    /**
     * @brief Strong reference to the managed AppKit window.
     */
    NSWindow* window_ = nullptr;

    /**
     * @brief Read the frame metrics.
     * @return The current frame metrics.
     */
    [[nodiscard]] WindowMetrics GetFrameMetrics() const noexcept override;

    /**
     * @brief Update the AppKit frame when the corresponding client pixels are ready.
     */
    void ApplyLiveFrame() noexcept;

    /**
     * @brief Geometry update waiting for the next live resize frame.
     */
    std::optional<CGRect> pending_live_frame_;

    /**
     * @brief Guards against recursive updates while a live resize frame is applied.
     */
    bool applying_live_frame_ = false;

    /**
     * @brief Whether AppKit is entering or leaving full screen.
     */
    bool fullscreen_transition_ = false;

    /**
     * @brief Window geometry corresponding to the submitted surface.
     */
    WindowMetrics submitted_geometry_{};

    /**
     * @brief Layer-backed Skia and input view, above the optional native material.
     */
    NSView* content_view_ = nullptr;

    /**
     * @brief Application-local input monitor installed while this window is modal-blocked.
     */
    id modal_input_monitor_ = nil;

    /**
     * @brief True while AppKit is updating the backing layer.
     */
    bool updating_layer_ = false;

    /**
     * @brief Work-loop paint started, allowing drawing after the caller attaches the content.
     */
    bool initial_paint_requested_ = false;

    /**
     * @brief First current-size frame is ready for the user to see.
     */
    bool first_frame_revealed_ = false;

    /**
     * @brief Latest window size or visibility action requested inside a layer update.
     */
    std::optional<WindowFrameAction> pending_frame_action_;

#if defined(NXR_UI_APPKIT_METAL)
    /**
     * @brief GPU renderer, absent while drawing with the CPU renderer.
     */
    std::unique_ptr<MetalRenderer> metal_;

    /**
     * @brief One software repair of non-deferrable geometry inside the same transaction.
     */
    bool raster_retry_ = false;
#endif

    /**
     * @brief CPU renderer owning recyclable AppKit frame buffers.
     */
    std::unique_ptr<AppKitRasterRenderer> raster_;

    /**
     * @brief Shared CPU drawables for large frames handed directly to Core Animation.
     */
    AppKitSharedRaster shared_raster_;

    /**
     * @brief Logical editor session currently exposed to AppKit while the window is key.
     */
    std::optional<std::uint64_t> editor_session_;

    /**
     * @brief Whether Cocoa is retiring a conversion and its callbacks must be ignored.
     */
    bool discarding_composition_ = false;

    /**
     * @brief Whether a native display callback is queued to retry a missing drawable.
     */
    bool metal_retry_pending_ = false;

    /**
     * @brief Pair the next presentation with the native resize.
     */
    bool metal_geometry_pending_ = false;

    /**
     * @brief Strong reference to the AppKit display link on macOS 14 or later.
     */
    CADisplayLink* display_link_ = nullptr;

    /**
     * @brief A logical one-shot request awaiting delivery on the current AppKit display link.
     */
    bool display_link_pending_ = false;

    /**
     * @brief Screen paired with the active AppKit display link, or nil before binding it.
     */
    NSScreen* display_link_screen_ = nil;

    /**
     * @brief AppKit cursor selected for the client area.
     */
    NSCursor* cursor_image_ = nil;

    /**
     * @brief Owned Core Video link used when an AppKit screen link is unavailable.
     */
    CVDisplayLinkRef video_display_link_ = nullptr;
};

}

#endif
