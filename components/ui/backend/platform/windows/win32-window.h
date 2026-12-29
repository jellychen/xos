/**
 * @file win32-window.h
 * @brief Declares the Win32 desktop window backend.
 */

#ifndef NXR_UI_BACKEND_PLATFORM_WINDOWS_WIN32_WINDOW_H
#define NXR_UI_BACKEND_PLATFORM_WINDOWS_WIN32_WINDOW_H

#include "../../window.h"
#include "../../resize-frame.h"
#include "../../win32-gpu-backend.h"
#include "win32-character-input.h"
#include "win32-ime-session.h"
#include "win32-wheel-settings.h"

#include <windows.h>
#include <dxgi.h>

#include <cstdint>
#include <optional>

namespace XOS::UI::Detail {

class Win32GpuRenderer;

class LayeredSurface;
class VerticalBlank;
class Win32Accessibility;
class Win32Composition;
class Win32FileDrop;
class Win32Frame;

/**
 * @brief Owns an HWND and sends top-down Skia pixels through GDI.
 */
class Win32Window final : public Window {
public:

    /**
     * @brief Create and show a Win32 window.
     * @param options Window properties and logical client size.
     * @param auxiliary Auxiliary.
     * @param frameAlpha Frame alpha.
     */
    explicit Win32Window(
        const WindowOptions& options,
        bool                 auxiliary  = false,
        bool                 frameAlpha = false);

    /**
     * @brief Release any surviving native window.
     */
    ~Win32Window() override;

    /**
     * @brief Check whether Win32 created an HWND.
     * @return True if creation succeeded.
     */
    [[nodiscard]] bool IsValid() const noexcept;

    /**
     * @brief Query the current zoom state of the native window.
     * @return True while the window is maximized.
     */
    [[nodiscard]] bool IsWindowMaximized() const noexcept override;

    /**
     * @brief Inspect resize composition state on the UI thread.
     * @return True until the outgoing visual is detached.
     */
    [[nodiscard]] bool HasResizeBacking() const noexcept;

    /**
     * @brief Inspect presentation storage on the window thread.
     * @return True when the renderer owns releasable swap-chain buffers.
     */
    [[nodiscard]] bool HasPresentationBuffers() const noexcept;

    /**
     * @brief Query local GPU memory for this process on the active adapter.
     * @return DXGI usage in bytes, or no value when unavailable.
     */
    [[nodiscard]] std::optional<std::uint64_t> GetLocalVideoMemoryBytes() const noexcept;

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

    /**
     * @brief Refresh native chrome colors and publish the client appearance.
     */
    void RefreshAppearance() noexcept;

    /**
     * @brief Publish logical focus changes to clients of the native provider.
     */
    void OnAccessibilityFocusChanged() override;

    /**
     * @brief Publish an update to the native UI Automation fragment.
     */
    void OnAccessibilityTreeChanged() noexcept override;

#if !defined(XOS_UI_DISABLE_VIEW_WEB_VIEW)
    /**
     * @brief Create a WebView2 controller for a native browser child.
     * @param ready Initialization status callback.
     * @return Browser adapter when enabled and supported by this window.
     */
    [[nodiscard]] std::shared_ptr<NativeWebView> CreateNativeWebView(
        NativeWebView::ReadyCallback ready) override;
#endif

    /**
     * @brief Update the native style used by WM_SETCURSOR in the client area.
     * @param cursor Requested cursor and bitmap fallback.
     */
    void SetNativeCursor(const Cursor& cursor) override;

    /**
     * @brief Request a native action from an application-drawn caption button.
     * @param action Minimize, maximize or restore request.
     * @return True when the platform accepted the request.
     */
    bool PerformNativeFrameAction(WindowFrameAction action) override;

    /**
     * @brief Set or clear the HWND's topmost stacking band without activating it.
     * @param enabled True for the topmost band.
     * @return True when Win32 accepts the ordering change.
     */
    bool SetNativeAlwaysOnTop(bool enabled) override;

    /**
     * @brief Free an application-created bitmap cursor before native teardown.
     */
    void ReleaseNativeCursor() noexcept;

    /**
     * @brief Dispatch a window message through the HWND's stored backend.
     * @param handle Native window.
     * @param message Win32 message kind.
     * @param wParam Message-specific word.
     * @param lParam Message-specific data.
     * @return Result according to the message contract.
     */
    static LRESULT CALLBACK HandleMessage(HWND handle, UINT message, WPARAM wParam, LPARAM lParam);

    /**
     * @brief Receive a message after the HWND has been associated.
     * @param message Win32 message kind.
     * @param wParam Message-specific word.
     * @param lParam Message-specific data.
     * @return Result according to the message contract.
     */
    LRESULT DispatchNativeMessage(UINT message, WPARAM wParam, LPARAM lParam);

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
     * @brief Update the current physical extent, DPI and display frequency.
     * @param displayChanged True when Win32 reports a display reconfiguration.
     */
    void UpdateMetrics(bool displayChanged = false) noexcept;

    /**
     * @brief DPI for native hit tests and logical sizes, including a proposed WM_DPICHANGED extent.
     * @return Dots per inch used to convert window metrics.
     */
    [[nodiscard]] UINT LayoutDpi() const noexcept;

    /**
     * @brief Draw into an offscreen backing before the desktop expands the HWND.
     * @param bounds Proposed nonclient calculation, in physical screen pixels.
     */
    void PrepareResize(const NCCALCSIZE_PARAMS& bounds) noexcept;

    /**
     * @brief Select the pending target only during offscreen preparation.
     * @return Geometry to draw or validate before native presentation.
     */
    [[nodiscard]] WindowMetrics GetFrameMetrics() const noexcept override {
        return preparing_resize_ ? resize_frame_.metrics_ : metrics_;
    }

    /**
     * @brief Refresh the DXGI output associated with the window's monitor.
     * @param monitor Current Win32 monitor handle.
     */
    void UpdateOutput(HMONITOR monitor) noexcept;

    /**
     * @brief Bring the Win32 IME candidate panel to the active caret.
     * @param state Current native input method context.
     */
    void UpdateNativeTextInput(const TextInputState& state) override;

    /**
     * @brief Synchronize the editing session before input reentered from a focus listener.
     */
    void SynchronizeEditorFocus();

    /**
     * @brief Deliver a complete native character to its original editor.
     * @param message Native character message kind.
     * @param value UTF-16 code unit or UTF-32 scalar.
     * @param flags Native message flags, including the repeat count.
     */
    void DispatchCharacter(UINT message, WPARAM value, LPARAM flags);

    /**
     * @brief Query candidate placement for IMM updates.
     * @return Caret geometry and session metadata.
     */
    [[nodiscard]] TextInputQuery GetTextInputUpdateQuery() const noexcept override;

    /**
     * @brief Handle a native composing or committed string.
     * @param flags GCS flags supplied by WM_IME_COMPOSITION.
     * @return True when the focused editor handled it.
     */
    bool HandleComposition(LPARAM flags);

    /**
     * @brief Update the Win32 window title.
     * @param title Borrowed UTF-8 title.
     */
    void SetNativeTitle(std::string_view title) override;

    /**
     * @brief Read cached native geometry.
     * @return Current drawable metrics.
     */
    [[nodiscard]] WindowMetrics GetNativeMetrics() const noexcept override;

    /**
     * @brief Report availability of Win32 no-activate tool windows.
     * @return True for this backend.
     */
    [[nodiscard]] bool SupportsNativeToolPopup() const noexcept override;

    /**
     * @brief Place an owned popup using the parent's DPI and the anchor monitor's work area.
     * @param owner Parent HWND wrapper.
     * @param placement Parent-client geometry in logical pixels.
     * @return True if the system accepted the frame.
     */
    bool PositionNativeToolPopup(Window& owner, const ToolPopupPlacement& placement) override;

    /**
     * @brief Subscribe asynchronously to the active DXGI output's next vertical blank.
     * @return True if the request was submitted to the wait thread.
     */
    bool ArmVSync() override;

    /**
     * @brief Report native VSync availability.
     * @return True while this backend can receive display ticks.
     */
    [[nodiscard]] bool HasNativeVSync() const noexcept override;

    /**
     * @brief Ask Win32 to run the next frame in WM_PAINT.
     */
    void ScheduleNativePaint() noexcept override;

    /**
     * @brief Allocate the ordinary Skia raster or the shared layered bitmap.
     * @param width Client width in physical pixels.
     * @param height Client height in physical pixels.
     * @return Raster surface, or empty on allocation failure.
     */
    [[nodiscard]] sk_sp<SkSurface> CreateSurface(int width, int height) override;

    /**
     * @brief Acquire the configured GPU or CPU frame surface.
     * @param metrics Current physical drawable dimensions.
     * @return Surface for the current native paint pass.
     */
    [[nodiscard]] sk_sp<SkSurface> AcquireFrameSurface(WindowMetrics metrics) override;

    /**
     * @brief Present the direct GPU back buffer or already-rasterized CPU pixels.
     * @param surface Completed Skia frame.
     * @return True when the native transport accepted the frame.
     */
    [[nodiscard]] bool PresentFrameSurface(SkSurface& surface) override;

    /**
     * @brief Restore the previous graphics context after painting.
     */
    void FinishFrameSurface() noexcept override;

    /**
     * @brief Present a top-down raster in the Win32 client or the layered compositor.
     * @param pixels Borrowed raster pixels.
     * @return True when Win32 accepted the frame.
     */
    [[nodiscard]] bool Present(const SkPixmap& pixels) override;

    /**
     * @brief Destroy this backend's HWND.
     */
    void DestroyNative() noexcept override;

    /**
     * @brief True when the client area occupies the full outer window.
     */
    bool borderless_ = false;

    /**
     * @brief Retain the caller's frame palette across desktop preference changes.
     */
    std::optional<bool> frame_dark_;

    /**
     * @brief Client decoration and independent shadow strips, if requested.
     */
    std::unique_ptr<Win32Frame> frame_;

    /**
     * @brief Suppress shadow windows until the first current client image is accepted.
     */
    bool first_frame_pending_ = true;

    /**
     * @brief Only release a compositor cloak installed by this window.
     */
    bool startup_cloaked_ = false;

    /**
     * @brief True when the window compositor consumes per-pixel alpha.
     */
    bool layered_ = false;

    /**
     * @brief Native bitmap shared with the current Skia surface.
     */
    sk_sp<LayeredSurface> layered_surface_;

    /**
     * @brief Shared desktop composition target for layered browser visuals.
     */
    std::shared_ptr<Win32Composition> composition_;

    /**
     * @brief OLE registration offering local file drops to opted-in components.
     */
    std::unique_ptr<Win32FileDrop> file_drop_;

    /**
     * @brief Hardware renderer when GPU mode was selected at startup.
     */
    std::unique_ptr<Win32GpuRenderer> gpu_;

    /**
     * @brief Whether the current GPU drawable reported exposure before the next host paint.
     */
    bool gpu_drawable_exposed_ = false;

    /**
     * @brief Next GPU candidate to try if the current transport fails.
     */
    Win32GpuBackend next_gpu_backend_;

    /**
     * @brief Restore the bitmap transport after a transparent GPU initialization or device failure.
     */
    void RestoreLayeredBitmap() noexcept;

    /**
     * @brief True when the borderless frame exposes resize hit zones.
     */
    bool resizable_ = false;

    /**
     * @brief Whether a native move or resize loop is active.
     */
    bool sizing_ = false;

    /**
     * @brief Whether the client surface is waiting for a size update.
     */
    bool resize_pending_ = false;

    /**
     * @brief True while calculating a new extent with the old client still on screen.
     */
    bool preparing_resize_ = false;

    /**
     * @brief Display density to apply with the next geometry update.
     */
    UINT pending_dpi_ = 0;

    /**
     * @brief Temporary backing for a CPU or DirectComposition resize.
     */
    ResizeFrame resize_frame_;

    /**
     * @brief Latest logical client size requested recursively during a proposed resize.
     */
    std::optional<SIZE> deferred_client_size_;

    /**
     * @brief Whether native non-client movement commands are allowed.
     */
    bool draggable_window_ = true;

    /**
     * @brief Minimum client extent in logical pixels, zero for a platform default.
     */
    POINT min_size_{};

    /**
     * @brief Maximum client extent in logical pixels, zero for an unrestricted axis.
     */
    POINT max_size_{};

    /**
     * @brief Owned HWND, cleared by WM_NCDESTROY.
     */
    HWND handle_ = nullptr;

    /**
     * @brief UI Automation adapter created on the first native accessibility request.
     */
    std::unique_ptr<Win32Accessibility> accessibility_;

    /**
     * @brief Borrowed client device context held only during WM_PAINT.
     */
    HDC paint_dc_ = nullptr;

    /**
     * @brief Earliest valid minimized-buffer timer delivery in uptime milliseconds.
     */
    ULONGLONG trim_after_ = 0;

    /**
     * @brief Current client-area cursor handle, or null for a hidden pointer.
     */
    HCURSOR client_cursor_ = nullptr;

    /**
     * @brief Owned custom cursor handle, distinct from shared system resources.
     */
    HCURSOR custom_cursor_ = nullptr;

    /**
     * @brief True while Win32 is tracking departure from the client area.
     */
    bool pointer_tracking_ = false;

    /**
     * @brief Current raster size, scale and output refresh rate.
     */
    WindowMetrics metrics_;

    /**
     * @brief Win32 handle of the monitor currently associated with the drawable.
     */
    HMONITOR monitor_ = nullptr;

    /**
     * @brief Owned DXGI interface for the selected monitor's vertical blank.
     */
    IDXGIOutput* output_ = nullptr;

    /**
     * @brief Deferred DXGI wait worker, stopped before destroying the native window.
     */
    std::unique_ptr<VerticalBlank> vertical_blank_;

    /**
     * @brief Generation of the current DXGI output request.
     */
    WPARAM display_generation_ = 0;

    /**
     * @brief Character decoder for the currently focused editor.
     */
    Win32CharacterInput character_input_;

    /**
     * @brief Logical editor focus session that owns the native composition.
     */
    std::uint64_t editor_focus_session_ = 0;

    /**
     * @brief Tracks the native composition stream across editor changes and nested messages.
     */
    Win32ImeSession ime_session_;

    /**
     * @brief True while this HWND and its logical editor both have focus.
     */
    bool editor_enabled_ = false;

    /**
     * @brief True while IMM can synchronously reply to cancellation of an old composition.
     */
    bool canceling_composition_ = false;

    /**
     * @brief True during a primary-button capture.
     */
    bool pressed_ = false;

    /**
     * @brief Last primary pen sample for the corresponding promoted mouse event.
     */
    float pen_pressure_ = 1.f;

    /**
     * @brief Whether the press belongs to a double-click gesture.
     */
    bool double_click_press_ = false;

    /**
     * @brief Screen position of the current native primary press for a possible window move.
     */
    std::optional<POINT> press_screen_;

    /**
     * @brief Native wheel preference cache refreshed by WM_SETTINGCHANGE.
     */
    Win32WheelSettings wheel_settings_;
};

}

#endif
