/**
 * @file x11-window.h
 * @brief Declares the native X11 surface and Present clock.
 */

#ifndef NXR_UI_BACKEND_PLATFORM_LINUX_X11_WINDOW_H
#define NXR_UI_BACKEND_PLATFORM_LINUX_X11_WINDOW_H

#include "../../../window.h"

#include "include/core/SkRect.h"

#include <xcb/xcb.h>
#include <xcb/sync.h>
#include <X11/Xlib.h>

namespace XOS::UI::Detail {

class EglRenderer;
class VulkanSwapchain;

class X11Connection;
class X11FileDrop;

/**
 * @brief Owns an X11 toplevel, a copy GC and an optional Present subscription.
 */
class X11Window final : public Window {
public:

    /**
     * @brief Construct and map an X11 native window.
     * @param connection Runtime that owns the XCB connection.
     * @param options Initial window properties.
     */
    X11Window(X11Connection& connection, const WindowOptions& options);

    /**
     * @brief Release remaining native X11 resources.
     */
    ~X11Window() override;

#if !defined(XOS_UI_DISABLE_VIEW_WEB_VIEW)
    /**
     * @brief Open a WPE browser composited in the X11 window's Skia scene.
     * @param ready Browser initialization callback.
     * @return New browser, or null when unavailable.
     */
    [[nodiscard]] std::shared_ptr<NativeWebView> CreateNativeWebView(
        NativeWebView::ReadyCallback ready) override;
#endif

    /**
     * @brief Dispatch one native X11 event.
     * @param event Borrowed event routed by XID.
     */
    void Dispatch(XEvent& event);

    /**
     * @brief Deliver a pointer event after converting native coordinates to logical pixels.
     * @param event Pointer event whose position is in native client pixels.
     */
    void ForwardPointer(PointerEvent event);

    /**
     * @brief Forward a native primary press or a discrete wheel step.
     * @param event Press or release with native client position.
     * @param button Native button number.
     * @param rootX Horizontal root-window coordinate in physical pixels.
     * @param rootY Vertical root-window coordinate in physical pixels.
     * @param time X server timestamp for handing pointer grabs to the window manager.
     * @param device XI2 master pointer, or zero for the core pointer.
     */
    void ForwardButton(
        PointerEvent    event,
        unsigned        button,
        int             rootX,
        int             rootY,
        xcb_timestamp_t time,
        int             device = 0);

    /**
     * @brief Clear hover after the native pointer leaves this window.
     */
    void ForwardPointerLeave();

    /**
     * @brief Resolve the display and redraw exposures once after an ordinary event batch.
     */
    void DispatchPendingUpdates() noexcept;

    /**
     * @brief Drain the next Present MSC completion or request error if available.
     * @return True when a completion or error was dispatched.
     */
    bool DispatchPresent() noexcept;

    /**
     * @brief Re-evaluate the current window's display mode.
     * @param topologyChanged True when RandR reported a changed display configuration.
     */
    void UpdateRefresh(bool topologyChanged = false) noexcept;

    /**
     * @brief Apply a changed desktop DPI without altering the native window bounds.
     * @param scale Current physical pixels per logical pixel.
     */
    void UpdateScale(float scale) noexcept;

    /**
     * @brief Native XID, or zero if construction failed.
     */
    xcb_window_t xid_ = XCB_WINDOW_NONE;

    /**
     * @brief Return the exclusive drawable and the window's present display assignment.
     * @return The current external drawable.
     */
    NativeDrawable GetExternalDrawable() const noexcept override;

    /**
     * @brief Query the current zoom state of the native window.
     * @return True while the window is maximized.
     */
    [[nodiscard]] bool IsWindowMaximized() const noexcept override {
        return maximized_;
    }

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

    friend class X11PointerInput;

    /**
     * @brief Logical pixel distance of one core or XI2 wheel increment.
     */
    static constexpr float wheel_step_ = 48;

    /**
     * @brief Retire the previous output's clock so new ticks can be requested.
     */
    void ResetPresentClock() noexcept;

    /**
     * @brief Release error tracking for a completed or obsolete media-stream counter request.
     */
    void DiscardPresentRequest() noexcept;

    /**
     * @brief Set a system cursor or upload a custom ARGB image through XRender.
     * @param cursor Resolved portable cursor style.
     */
    void SetNativeCursor(const XOS::UI::Cursor& cursor) override;

    /**
     * @brief Request a native action from an application-drawn caption button.
     * @param action Minimize, maximize or restore request.
     * @return True when the platform accepted the request.
     */
    bool PerformNativeFrameAction(WindowFrameAction action) override;

    /**
     * @brief Update the window manager's persistent above state.
     * @param enabled True to request placement above ordinary windows.
     * @return True when the request was flushed to the display.
     */
    bool SetNativeAlwaysOnTop(bool enabled) override;

    /**
     * @brief Add or remove EWMH state flags through the window manager.
     * @param enabled True to add the state flags.
     * @param first First state atom.
     * @param second Optional second state atom in the same request.
     * @return True when the request was flushed to the display.
     */
    bool RequestState(bool enabled, xcb_atom_t first, xcb_atom_t second = XCB_ATOM_NONE);

    /**
     * @brief Translate a key press using its layout and optional XIM context.
     * @param event Native key event, already passed through XFilterEvent.
     */
    void HandleKey(XKeyEvent& event);

    /**
     * @brief Enable native editor focus and position the XIM preedit UI.
     * @param state Current editing context.
     */
    void UpdateNativeTextInput(const TextInputState& state) override;

    /**
     * @brief Query the input context used by XIM.
     * @return Session metadata and candidate geometry when using positioned preedit.
     */
    [[nodiscard]] TextInputQuery GetTextInputUpdateQuery() const noexcept override;

    /**
     * @brief Send ICCCM size constraints for the current display scale.
     */
    void UpdateSizeHints() noexcept;

    /**
     * @brief Hand the active primary pointer press to the native window manager.
     * @return True when a native window move was submitted.
     */
    bool BeginNativeMove() override;

    /**
     * @brief Hand a press on an undecorated window edge to the active window manager.
     * @param event Press in physical client coordinates.
     * @return True when an EWMH resize started and the application should skip the press.
     */
    bool BeginEdgeResize(PointerEvent event);

    /**
     * @brief Release the input grab and request native movement or resizing for the current press.
     * @param direction Pointer operation encoded as an EWMH move/resize direction.
     * @return True when the active window manager advertised support and the request was sent.
     */
    bool BeginMoveResize(std::uint32_t direction);

    /**
     * @brief Send a client message to the window manager for the active native frame operation.
     * @param operation The EWMH move/resize atom.
     * @param direction EWMH move, direction of resizing or cancellation.
     * @return True after the X server accepted the message.
     */
    bool SendMoveResize(xcb_atom_t operation, std::uint32_t direction);

    /**
     * @brief Claim the X11 clipboard for this session.
     * @param text Borrowed UTF-16 clipboard text.
     * @return True if the X server accepted ownership.
     */
    bool SetNativeClipboardText(std::u16string_view text) override;

    /**
     * @brief Request conversion of the X11 clipboard selection.
     * @param callback Owned UI-thread completion.
     * @return True when accepted.
     */
    bool RequestNativeClipboardText(ClipboardTextCallback callback) override;

    /**
     * @brief Update both UTF-8 title properties consumed by window managers.
     * @param title UTF-8 title.
     */
    void SetNativeTitle(std::string_view title) override;

    /**
     * @brief Return current drawable properties.
     * @return Metrics with zero extent when unmapped.
     */
    [[nodiscard]] WindowMetrics GetNativeMetrics() const noexcept override;

    /**
     * @brief Report support for override-redirect menus owned by this drawable.
     * @return True on X11.
     */
    [[nodiscard]] bool SupportsNativeToolPopup() const noexcept override;

    /**
     * @brief Place a nonactivating menu in root coordinates.
     * @param owner Parent with a mapped drawable.
     * @param placement Anchor and size in the parent's logical client coordinates.
     * @return True if a placement was sent or already matched.
     */
    bool PositionNativeToolPopup(Window& owner, const ToolPopupPlacement& placement) override;

    /**
     * @brief Request one X11 Present media stream counter notification.
     * @return True if a native request was issued.
     */
    bool ArmVSync() override;

    /**
     * @brief Report native VSync availability.
     * @return True while this backend can receive display ticks.
     */
    [[nodiscard]] bool HasNativeVSync() const noexcept override;

    /**
     * @brief Post a local X11 exposure event without clearing the current window pixels.
     */
    void ScheduleNativePaint() override;

    /**
     * @brief Acquire the configured GPU or CPU frame surface.
     * @param metrics Current physical drawable dimensions.
     * @return Surface for the current native paint pass.
     */
    [[nodiscard]] sk_sp<SkSurface> AcquireFrameSurface(WindowMetrics metrics) override;

    /**
     * @brief Swap a native EGL drawable or submit staged pixels through XCB.
     * @param surface Completed frame from AcquireFrameSurface.
     * @return True after the selected native path accepts the frame.
     */
    [[nodiscard]] bool PresentFrameSurface(SkSurface& surface) override;

    /**
     * @brief Restore the previous graphics context after painting.
     */
    void FinishFrameSurface() noexcept override;

    /**
     * @brief Submit a Skia raster in bounded X11 requests.
     * @param pixels Borrowed BGRA pixels.
     * @return True when the raster requests were flushed.
     */
    [[nodiscard]] bool Present(const SkPixmap& pixels) override;

    /**
     * @brief Unregister and free this window's native resources.
     */
    void DestroyNative() noexcept override;

    /**
     * @brief Borrowed runtime, copy GC and optional Present event queue.
     */
    X11Connection& backend_;

    /**
     * @brief Whether the window manager can resize this window.
     */
    bool resizable_;

    /**
     * @brief Minimum logical client dimensions, zero for an unspecified axis.
     */
    SkISize min_size_;

    /**
     * @brief Maximum logical client dimensions, zero for an unspecified axis.
     */
    SkISize max_size_;

    /**
     * @brief Last translated client origin, invalidated by a native configure event.
     */
    std::optional<SkIPoint> client_origin_;

    /**
     * @brief Last frame requested for an override-redirect dropdown.
     */
    SkIRect popup_frame_ = SkIRect::MakeEmpty();

    /**
     * @brief EGL drawing device when GPU mode was selected at startup.
     */
    std::unique_ptr<EglRenderer> egl_;

#if defined(NXR_UI_VULKAN)
    /**
     * @brief Native Vulkan GPU renderer, selected before EGL during the first paint.
     */
    std::unique_ptr<VulkanSwapchain> vulkan_;

    /**
     * @brief Whether this GPU window still needs to try a Vulkan surface.
     */
    bool try_vulkan_ = false;
#endif

    /**
     * @brief Number of remaining EGL providers in the ANGLE then system sequence.
     */
    unsigned egl_candidates_ = 0;

    /**
     * @brief X11 visual matched by the native EGL configuration if Vulkan is unavailable.
     */
    xcb_visualid_t native_visual_ = XCB_NONE;

    /**
     * @brief Owned X11 graphics context used for raster upload.
     */
    xcb_gcontext_t gc_ = XCB_NONE;

    /**
     * @brief Assemble striped CPU uploads offscreen and publish the complete image in one copy.
     */
    xcb_pixmap_t raster_pixmap_ = XCB_NONE;

    /**
     * @brief Allocated capacity of the software drawing buffer.
     */
    SkISize raster_capacity_{};

    /**
     * @brief Pipeline the server geometry query with drawing, only for size changes.
     */
    std::optional<xcb_get_geometry_cookie_t> geometry_query_;

    /**
     * @brief Whether the next configure event must confirm the requested dimensions.
     */
    bool verify_extent_ = true;

    /**
     * @brief Colormap owned by a transparent drawable whose visual differs from the root.
     */
    xcb_colormap_t colormap_ = XCB_NONE;

    /**
     * @brief Native depth used by XCB bitmap uploads for this drawable.
     */
    std::uint8_t depth_ = 0;

    /**
     * @brief Optional queue for events belonging to this Present subscription.
     */
    xcb_special_event_t* present_events_ = nullptr;

    /**
     * @brief Native Present selection identity.
     */
    std::uint32_t present_id_ = 0;

    /**
     * @brief Latest media-stream counter request serial.
     */
    std::uint32_t present_serial_ = 0;

    /**
     * @brief Checked XCB request awaiting a Present completion or a protocol error.
     */
    xcb_void_cookie_t present_request_{};

    /**
     * @brief RandR output used for the current drawable metrics.
     */
    std::uint64_t output_id_ = 0;

    /**
     * @brief True when the current Present clock returns invalid timing or rejects a tick request.
     */
    bool present_clock_invalid_ = false;

    /**
     * @brief Latest native media-stream counter used to target the adjacent refresh.
     */
    std::uint64_t present_msc_ = 0;

    /**
     * @brief X Server timestamp in microseconds associated with the latest native counter.
     */
    std::uint64_t present_ust_ = 0;

    /**
     * @brief Local time at which the latest Present completion was delivered.
     */
    Clock::time_point present_received_;

    /**
     * @brief Recent native period used to distinguish ongoing work from a resumed window.
     */
    std::chrono::microseconds present_period_{};

    /**
     * @brief Owned XIM input context associated with this client window.
     */
    XIC input_context_ = nullptr;

    /**
     * @brief True while the editor and its native window both have keyboard focus.
     */
    bool editor_enabled_ = false;

    /**
     * @brief Logical focus session that owns the pending XIM input.
     */
    std::uint64_t editor_focus_session_ = 0;

    /**
     * @brief Owned server-side cursor resource installed on this window.
     */
    xcb_cursor_t cursor_handle_ = XCB_CURSOR_NONE;

    /**
     * @brief WM_PROTOCOLS atom used to recognize close messages.
     */
    xcb_atom_t protocols_ = XCB_ATOM_NONE;

    /**
     * @brief A WM request precedes its ConfigureNotify, possibly in a different dispatch batch.
     */
    xcb_atom_t sync_request_ = XCB_ATOM_NONE;

    /**
     * @brief X11 synchronization counter updated after a resize frame is presented.
     */
    xcb_sync_counter_t sync_counter_ = XCB_NONE;

    /**
     * @brief Pending synchronization value requested by the window manager.
     */
    std::optional<xcb_sync_int64_t> next_sync_;

    /**
     * @brief Counter value associated with the current configure event.
     */
    std::optional<xcb_sync_int64_t> configured_sync_;

    /**
     * @brief Xdnd receiver associated with the client XID.
     */
    std::unique_ptr<X11FileDrop> file_drop_;

    /**
     * @brief WM_DELETE_WINDOW atom requested during native close.
     */
    xcb_atom_t delete_window_ = XCB_ATOM_NONE;

    /**
     * @brief Most recent client geometry and backing scale.
     */
    WindowMetrics metrics_;

    /**
     * @brief Root-space physical x coordinate of the current primary-button press.
     */
    int press_x_ = 0;

    /**
     * @brief Initial placement request pending window manager configuration.
     */
    std::optional<WindowAnchor> initial_anchor_;

    /**
     * @brief Root-space physical y coordinate of the current primary-button press.
     */
    int press_y_ = 0;

    /**
     * @brief Server timestamp of the current primary-button press.
     */
    xcb_timestamp_t press_time_ = XCB_CURRENT_TIME;

    /**
     * @brief XI2 master pointer holding the implicit press grab, or zero for a core press.
     */
    int press_device_ = 0;

    /**
     * @brief Pending native frame operation, retained in case the client receives its release.
     */
    xcb_atom_t move_resize_atom_ = XCB_ATOM_NONE;

    /**
     * @brief True for resizable client-decorated windows managed by the window manager.
     */
    bool resize_from_client_ = false;

    /**
     * @brief True when XI2 supplies the window's native pointer events.
     */
    bool xi_pointer_ = false;

    /**
     * @brief True while the window is mapped to an X11 drawable.
     */
    bool mapped_ = false;

    /**
     * @brief Whether native window state reports maximization.
     */
    bool maximized_ = false;

    /**
     * @brief Whether a map or configure event requires resolving the current output.
     */
    bool refresh_pending_ = false;

    /**
     * @brief Whether the current native event batch contains a completed exposure sequence.
     */
    bool expose_pending_ = false;

    /**
     * @brief Whether an internally posted paint reached the native event batch.
     */
    bool redraw_pending_ = false;

    /**
     * @brief True once the X server has already destroyed this window.
     */
    bool destroyed_ = false;
};
}

#endif
