/**
 * @file wayland-window.h
 * @brief Declares a native Wayland xdg-shell window.
 */

#ifndef NXR_UI_BACKEND_PLATFORM_LINUX_WAYLAND_WINDOW_H
#define NXR_UI_BACKEND_PLATFORM_LINUX_WAYLAND_WINDOW_H

#include "../../../tool-popup-placement.h"
#include "../../../window.h"

#include "include/core/SkSize.h"

#include <wayland-client.h>

#include <array>
#include <optional>
#include <set>

struct wl_egl_window;

namespace XOS::UI::Detail {

class EglRenderer;
class VulkanSwapchain;

class ShmBuffer;
class WaylandConnection;

/**
 * @brief Owns one Wayland toplevel, its shared buffers and frame callback.
 */
class WaylandWindow final : public Window {
public:

    /**
     * @brief Refresh the compositor role after a registry or capability change.
     * @return True if the operation succeeds.
     */
    bool UpdateBackdrop();

    /**
     * @brief Check the seat and compositor for toplevel drag support.
     * @return True if a local drag can carry a native window.
     */
    [[nodiscard]] bool SupportsSurfaceDrag() const noexcept override;

    /**
     * @brief Start same-application drag routing with the captured pointer serial.
     * @param moving Window to carry or null for data-device routing only.
     * @param grip Position of the pointer within the moving window.
     * @param handler Local drop receiver on the display thread.
     * @return True if the press was handed to the compositor.
     */
    [[nodiscard]] bool BeginSurfaceDrag(Window* moving, SkPoint grip, SurfaceDragHandler handler)
        override;

#if !defined(XOS_UI_DISABLE_VIEW_WEB_VIEW)
    /**
     * @brief Open a WPE browser composited in the Wayland window's Skia scene.
     * @param ready Browser initialization callback.
     * @return New browser, or null when unavailable.
     */
    [[nodiscard]] std::shared_ptr<NativeWebView> CreateNativeWebView(
        NativeWebView::ReadyCallback ready) override;
#endif

    /**
     * @brief Create a Wayland surface and request its initial size configuration.
     * @param backend Borrowed live Wayland connection.
     * @param options Initial title, size and behavior.
     */
    WaylandWindow(WaylandConnection& backend, const WindowOptions& options);

    /**
     * @brief Destroy the remaining Wayland objects.
     */
    ~WaylandWindow() override;

    /**
     * @brief Check whether Wayland created all mandatory window objects.
     * @return True for an initialized toplevel.
     */
    [[nodiscard]] bool IsValid() const noexcept;

    /**
     * @brief Query the current zoom state of the native window.
     * @return True while the window is maximized.
     */
    [[nodiscard]] bool IsWindowMaximized() const noexcept override {
        return maximized_;
    }

    /**
     * @brief Deliver native logical input to the window client.
     * @param event Native logical coordinates normalized for the client.
     * @param serial Native button serial when initiating an implicit grab.
     */
    void ForwardPointer(PointerEvent event, std::uint32_t serial = 0);

    /**
     * @brief Forget the previous pointer location when the compositor leaves the surface.
     */
    void ForwardPointerLeave();

    /**
     * @brief Recompute display properties after output geometry or membership changes.
     * @param removed Output proxy about to be removed, if any.
     */
    void UpdateOutputs(wl_output* removed = nullptr);

    /**
     * @brief Deliver a native keyboard or input method event.
     * @param event Translated input.
     * @return True if the window client handled it.
     */
    bool ForwardTextInput(const TextInputEvent& event);

    /**
     * @brief Offer a physical Wayland key to the focused scene component.
     * @param event Native key event before desktop command translation.
     * @return True when the component consumed it.
     */
    bool ForwardKeyInput(const KeyEvent& event);

    /**
     * @brief Reflect keyboard focus received from the compositor.
     * @param focused True when the compositor directs keyboard input to the window.
     */
    void OnKeyboardFocusChanged(bool focused) noexcept;

    /**
     * @brief Query the editor context of this Wayland window.
     * @param query Requested text and candidate geometry.
     * @return Current editor context.
     */
    [[nodiscard]] TextInputState GetEditorState(TextInputQuery query) const;

    /**
     * @brief Record genuine keyboard input for clipboard and activation requests.
     * @param serial Compositor keyboard input serial.
     */
    void RecordKeyboardSerial(std::uint32_t serial) noexcept;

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
     * @brief Apply a window anchor using the platform work area.
     * @param anchor Reference point or element for positioning.
     * @return True if the operation succeeds.
     */
    bool PlaceNative(WindowAnchor anchor) override;

    /**
     * @brief Request a native stacking layer for a positioned overlay.
     * @param enabled Native always on top to apply.
     * @return True if the change to native always on top was accepted.
     */
    bool SetNativeAlwaysOnTop(bool enabled) override;

private:

    /**
     * @brief Install a cursor for this surface when it owns compositor pointer focus.
     * @param cursor Assigned portable cursor style.
     */
    void SetNativeCursor(const Cursor& cursor) override;

    /**
     * @brief Request a native action from an application-drawn caption button.
     * @param action Minimize, maximize or restore request.
     * @return True when the platform accepted the request.
     */
    bool PerformNativeFrameAction(WindowFrameAction action) override;

    /**
     * @brief Request activation through the compositor's optional token protocol.
     * @return True when an activation token request is pending.
     */
    bool RequestActivation();

    /**
     * @brief Consume a token and ask the compositor to activate this window.
     * @param data Window waiting for the token.
     * @param proxy Token request completed by the compositor.
     * @param token Opaque compositor token.
     */
    static void OnActivationToken(void* data, wl_proxy* proxy, const char* token);

    /**
     * @brief Remember whether the compositor drew a native title bar or resize borders.
     * @param data Borrowed WaylandWindow.
     * @param decoration Associated native decoration proxy.
     * @param mode Negotiated xdg-decoration mode.
     */
    static void OnDecoration(void* data, wl_proxy* decoration, std::uint32_t mode);

    /**
     * @brief Begin native resizing if an undecorated window's edge was pressed.
     * @param event Primary pointer press in client coordinates.
     * @param serial Native input serial.
     * @return True if the compositor took over resizing.
     */
    bool ResizeFromEdge(PointerEvent event, std::uint32_t serial);

    /**
     * @brief Stage the toplevel size and state for the next surface configure.
     * @param data Borrowed WaylandWindow.
     * @param toplevel Native toplevel receiving the event.
     * @param width Suggested width in logical pixels, or zero for client choice.
     * @param height Suggested height in logical pixels, or zero for client choice.
     * @param states Borrowed compositor state array.
     */
    static void
    OnToplevelConfigure(void* data, wl_proxy* toplevel, int width, int height, wl_array* states);

    /**
     * @brief Defer native toplevel close to the UI pump.
     * @param data Borrowed WaylandWindow.
     * @param toplevel Native toplevel receiving the close request.
     */
    static void OnClose(void* data, wl_proxy* toplevel);

    /**
     * @brief Apply the staged toplevel state and acknowledge its configure serial.
     * @param data Borrowed WaylandWindow.
     * @param surface Native xdg_surface.
     * @param serial Configure serial.
     */
    static void OnConfigure(void* data, wl_proxy* surface, std::uint32_t serial);

    /**
     * @brief Add a display to the set covered by this window.
     * @param data Borrowed WaylandWindow.
     * @param surface Surface receiving the output event.
     * @param output Native output entered by the surface.
     */
    static void OnEnter(void* data, wl_surface* surface, wl_output* output);

    /**
     * @brief Remove a display from the set covered by this window.
     * @param data Borrowed WaylandWindow.
     * @param surface Surface receiving the output event.
     * @param output Native output left by the surface.
     */
    static void OnLeave(void* data, wl_surface* surface, wl_output* output);

    /**
     * @brief Apply the compositor's preferred fractional scale for this surface.
     * @param data Borrowed window receiving the scale change.
     * @param proxy Per-surface scale endpoint.
     * @param scale Numerator in units of 1/120 logical-to-physical scale.
     */
    static void OnPreferredScale(void* data, wl_proxy* proxy, std::uint32_t scale);

    /**
     * @brief Release one frame wait on the compositor's next tick.
     * @param data Borrowed WaylandWindow.
     * @param callback One-shot callback to destroy.
     * @param time Wraparound compositor timestamp in milliseconds.
     */
    static void OnFrame(void* data, wl_callback* callback, std::uint32_t time);

    /**
     * @brief Hand the active primary pointer press to the native window manager.
     * @return True when a native window move was submitted.
     */
    bool BeginNativeMove() override;

    /**
     * @brief Submit new text to the Wayland seat clipboard.
     * @param text Borrowed validated UTF-16 text.
     * @return True if the selection change was sent to the compositor.
     */
    bool SetNativeClipboardText(std::u16string_view text) override;

    /**
     * @brief Read clipboard text asynchronously from the connection's selected offer.
     * @param callback Owned result callback.
     * @return True if the read was accepted.
     */
    bool RequestNativeClipboardText(ClipboardTextCallback callback) override;

    /**
     * @brief Refresh the active compositor text input context.
     * @param state Current editor state.
     */
    void UpdateNativeTextInput(const TextInputState& state) override;

    /**
     * @brief Choose the editor context needed by the active Wayland input path.
     * @return Bounded context for text-input-v3, summary for local keyboard composition.
     */
    [[nodiscard]] TextInputQuery GetTextInputUpdateQuery() const noexcept override;

    /**
     * @brief Update the native title property.
     * @param title Borrowed UTF-8 title.
     */
    void SetNativeTitle(std::string_view title) override;

    /**
     * @brief Report current logical geometry converted to buffer pixels.
     * @return Zero extent until configured or while there are no writable buffers.
     */
    [[nodiscard]] WindowMetrics GetNativeMetrics() const noexcept override;

    /**
     * @brief Check for a mapped owner and a compositor supporting popup repositioning.
     * @return True for toplevels on xdg-shell version 3 or later.
     */
    [[nodiscard]] bool SupportsNativeToolPopup() const noexcept override;

    /**
     * @brief Reposition the mapped popup using the compositor.
     * @param owner Mapped parent supplied when creating the popup role.
     * @param placement Requested anchor geometry.
     * @return True when the same positioner can be retained or the request was queued.
     */
    bool PositionNativeToolPopup(Window& owner, const ToolPopupPlacement& placement) override;

    /**
     * @brief Destroy the popup role immediately before another menu can be opened.
     */
    void DismissNativeToolPopup() noexcept override;

    /**
     * @brief Stage the size suggested by the compositor's popup positioner.
     * @param data Borrowed WaylandWindow.
     * @param popup Role receiving the event.
     * @param x Applied horizontal offset.
     * @param y Applied vertical offset.
     * @param width Logical width of the configured surface.
     * @param height Logical height of the configured surface.
     */
    static void OnPopupConfigure(void* data, wl_proxy* popup, int x, int y, int width, int height);

    /**
     * @brief Handle compositor dismissal and invalidate the owning control.
     * @param data Borrowed WaylandWindow.
     * @param popup Dismissed role.
     */
    static void OnPopupDone(void* data, wl_proxy* popup);

    /**
     * @brief Request a frame callback to include in the next surface commit.
     * @return True when the callback was created.
     */
    bool QueueFrameCallback();

    /**
     * @brief Subscribe to a Wayland frame callback.
     * @return True if the mapped surface has requested a frame callback.
     */
    bool ArmVSync() override;

    /**
     * @brief Prepare the native surface before an external renderer presents a frame.
     */
    void PrepareExternalFrame() noexcept override;

    /**
     * @brief Report native VSync availability.
     * @return True while this backend can receive display ticks.
     */
    [[nodiscard]] bool HasNativeVSync() const noexcept override;

    /**
     * @brief Paint pending damage from the application event loop after protocol dispatch.
     */
    void ScheduleNativePaint() noexcept override;

    /**
     * @brief Attach a shared-memory buffer and commit the raster frame.
     * @param pixels Current borrowed BGRA raster.
     * @return True after queuing the surface commit.
     */
    [[nodiscard]] bool Present(const SkPixmap& pixels) override;

    /**
     * @brief Swap an EGL window buffer or attach already-rasterized CPU pixels.
     * @param surface Completed Skia frame.
     * @return True after the native buffer is committed.
     */
    [[nodiscard]] bool PresentFrameSurface(SkSurface& surface) override;

    /**
     * @brief Select or resize one buffer which the compositor no longer uses.
     * @param width Physical frame width.
     * @param height Physical frame height.
     * @return Borrowed writable buffer or null if none can be prepared.
     */
    [[nodiscard]] ShmBuffer* PrepareBuffer(int width, int height);

    /**
     * @brief Send a filled Wayland buffer to the compositor.
     * @param buffer Buffer just marked for attachment, or null if preparation failed.
     * @return True once the buffer is attached and committed.
     */
    [[nodiscard]] bool CommitBuffer(wl_buffer* buffer);

    /**
     * @brief Queue the buffer scale and logical viewport for the native frame commit.
     */
    void ApplyBufferScale();

    /**
     * @brief Publish mapping and geometry state after either native submission path.
     */
    void OnFrameCommitted();

    /**
     * @brief Destroy EGL resources before releasing the Wayland drawable.
     */
    void RetireEgl() noexcept;

    /**
     * @brief Acquire the configured GPU or CPU frame surface.
     * @param metrics Current physical drawable dimensions.
     * @return Surface for the current native paint pass.
     */
    [[nodiscard]] sk_sp<SkSurface> AcquireFrameSurface(WindowMetrics metrics) override;

    /**
     * @brief Restore the previous graphics context after painting.
     */
    void FinishFrameSurface() noexcept override;

    /**
     * @brief Unregister the surface and destroy Wayland proxies in role order.
     */
    void DestroyNative() noexcept override;

    /**
     * @brief Native connection, which outlives the surface.
     */
    WaylandConnection& backend_;

    /**
     * @brief Owned Wayland surface. Becomes visible after its first buffer commit.
     */
    wl_surface* surface_ = nullptr;

    /**
     * @brief Background effect used by the wayland window.
     */
    wl_proxy* background_effect_ = nullptr;

    /**
     * @brief Surface formats cannot change in place when the compositor enables blur later.
     * @return True if the surface requires an alpha channel.
     */
    [[nodiscard]] bool NeedsAlphaBuffers() const noexcept {
        return IsPerPixelTransparent() || GetBackdropState().requested_ != WindowBackdrop::NONE;
    }

    /**
     * @brief Optional per-surface object delivering compositor scale updates.
     */
    wl_proxy* fractional_scale_ = nullptr;

    /**
     * @brief Optional viewport mapping buffer pixels to the compositor's logical extent.
     */
    wl_proxy* viewport_ = nullptr;

    /**
     * @brief Last preferred scale numerator, or zero while using integer output scale.
     */
    std::uint32_t preferred_scale_ = 0;

    /**
     * @brief Last scale sent to the surface, or zero before its first buffer.
     */
    int queued_buffer_scale_ = 0;

    /**
     * @brief Last logical viewport destination queued for this surface.
     */
    SkISize queued_destination_ = SkISize::MakeEmpty();

    /**
     * @brief EGL drawing device when GPU mode was selected at startup.
     */
    std::unique_ptr<EglRenderer> egl_;

    /**
     * @brief Native EGL drawable attached to surface_ and sized in physical pixels.
     */
    wl_egl_window* egl_window_ = nullptr;

    /**
     * @brief Physical extent last requested from the Wayland EGL bridge.
     */
    SkISize egl_size_ = SkISize::MakeEmpty();

#if defined(NXR_UI_VULKAN)
    /**
     * @brief Vulkan renderer presenting native buffers to this Wayland surface.
     */
    std::unique_ptr<VulkanSwapchain> vulkan_;

    /**
     * @brief Whether the first configured frame should probe native Vulkan.
     */
    bool try_vulkan_ = false;
#endif

    /**
     * @brief Number of remaining EGL providers in the ANGLE then system sequence.
     */
    unsigned egl_candidates_ = 0;

    /**
     * @brief Owned xdg_surface role.
     */
    wl_proxy* shell_surface_ = nullptr;

    /**
     * @brief Exclusive layer role, mutually exclusive with xdg_toplevel.
     */
    wl_proxy* overlay_ = nullptr;

    /**
     * @brief Requested top-left position relative to the selected output.
     */
    std::pair<int, int> overlay_offset_{};

    /**
     * @brief Whether the compositor determines placement from the anchor.
     */
    bool compositor_anchored_ = false;

    /**
     * @brief Left and top coordinates of the selected output, refreshed on display notifications.
     */
    std::pair<int, int> output_origin_{};

    /**
     * @brief Owned toplevel role and window management endpoint.
     */
    wl_proxy* toplevel_ = nullptr;

    /**
     * @brief Owned compositor popup role for a tool menu instead of a toplevel.
     */
    wl_proxy* popup_ = nullptr;

    /**
     * @brief Last placement sent for the popup role.
     */
    std::optional<ToolPopupPlacement> popup_placement_;

    /**
     * @brief Increasing client token for reposition transactions.
     */
    std::uint32_t reposition_token_ = 0;

    /**
     * @brief Optional decoration object which must be destroyed before the toplevel.
     */
    wl_proxy* decoration_ = nullptr;

    /**
     * @brief Optional compositor modal hint associated with the owned xdg_toplevel.
     */
    wl_proxy* modal_dialog_ = nullptr;

    /**
     * @brief Outstanding activation token request owned by this native surface.
     */
    wl_proxy* activation_token_ = nullptr;

    /**
     * @brief A local minimization request is awaiting a later activation.
     */
    bool minimize_requested_ = false;

    /**
     * @brief Maximized state from the compositor, independent of client resize requests.
     */
    bool maximized_ = false;

    /**
     * @brief Suppress client resize handles in maximized and fullscreen windows.
     */
    bool constrained_ = false;

    /**
     * @brief Outstanding one-shot frame callback.
     */
    wl_callback* frame_ = nullptr;

    /**
     * @brief Extended frame timestamp in compositor milliseconds, for diagnostics only.
     */
    std::optional<std::uint64_t> compositor_frame_ms_;

    /**
     * @brief Outputs intersecting the surface, borrowed from the registry.
     */
    std::set<wl_output*> outputs_;

    /**
     * @brief Bounded presentation pool, with busy entries protected by wl_buffer.release.
     */
    std::array<std::unique_ptr<ShmBuffer>, 3> buffers_;

    /**
     * @brief Size and state supplied by the compositor before the configure serial.
     */
    struct ToplevelConfiguration {
        /**
         * @brief Suggested logical width, or zero when the client chooses.
         */
        int width_ = 0;

        /**
         * @brief Suggested logical height, or zero when the client chooses.
         */
        int height_ = 0;

        /**
         * @brief True when a maximized or fullscreen state controls the geometry.
         */
        bool constrained_ = false;

        /**
         * @brief Maximized and activated states belonging to this configuration.
         */
        bool maximized_ = false;

        /**
         * @brief Whether the compositor reports the toplevel as active.
         */
        bool activated_ = false;
    };

    /**
     * @brief Toplevel state waiting for the next xdg_surface.configure event.
     */
    std::optional<ToplevelConfiguration> pending_configure_;

    /**
     * @brief Newer xdg serials supersede earlier ones until the matching content commit.
     */
    std::optional<std::uint32_t> pending_ack_;

    /**
     * @brief Current configured client width in logical pixels.
     */
    int width_ = 0;

    /**
     * @brief Current configured client height in logical pixels.
     */
    int height_ = 0;

    /**
     * @brief Last width in normal window state, used when restoring without a width hint.
     */
    int normal_width_ = 0;

    /**
     * @brief Last height in normal window state, used when restoring without a height hint.
     */
    int normal_height_ = 0;

    /**
     * @brief Integer buffer scale across the outputs covered by this surface.
     */
    int scale_ = 1;

    /**
     * @brief Entered output used for metrics when a surface spans outputs.
     */
    std::uint64_t output_id_ = 0;

    /**
     * @brief Current output mode in hertz, or zero before monitor entry.
     */
    float refresh_hz_ = 0;

    /**
     * @brief True when the application allows interactive resizing.
     */
    bool resizable_ = true;

    /**
     * @brief True when the compositor provides native window decorations.
     */
    bool server_decorations_ = false;

    /**
     * @brief Decoration mode awaiting the matching xdg_surface.configure.
     */
    std::optional<bool> pending_server_decorations_;

    /**
     * @brief True when a decorated toplevel can fall back to client-side chrome.
     */
    bool wants_decorations_ = false;

    /**
     * @brief Serial of the pointer-button press currently being dispatched.
     */
    std::uint32_t move_serial_ = 0;

    /**
     * @brief Primary press retained until release for a drag starting after the motion threshold.
     */
    std::uint32_t drag_serial_ = 0;

    /**
     * @brief True once the initial configure has been acknowledged.
     */
    bool configured_ = false;

    /**
     * @brief True after the first successful presentation.
     */
    bool mapped_ = false;

    /**
     * @brief True when the next commit must include a newly sized or scaled buffer.
     */
    bool needs_geometry_frame_ = true;

    /**
     * @brief True while the compositor holds every current raster buffer.
     */
    bool frame_stalled_ = false;
};

}

#endif
