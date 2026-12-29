/**
 * @file wayland-connection.h
 * @brief Owns the native Wayland connection, registry and pointer seat.
 */

#ifndef NXR_UI_BACKEND_PLATFORM_LINUX_WAYLAND_CONNECTION_H
#define NXR_UI_BACKEND_PLATFORM_LINUX_WAYLAND_CONNECTION_H

#include "background-effect.h"
#include "../../desktop-backend.h"
#include "../desktop-egl-displays.h"
#include "../linux-appearance.h"

#include "../../../cursor.h"

#include <EGL/egl.h>
#include <wayland-client.h>

#include <map>
#include <set>

namespace XOS::UI::Detail {

class WaylandWindow;
class WaylandTextInput;
class WaylandClipboard;
struct PointerState;

/**
 * @brief Owns one Wayland connection and routes events on the calling thread.
 */
class WaylandConnection final : public DesktopBackend {
public:

    /**
     * @brief Adopt a connected display and bind the initial globals.
     * @param display Owned Wayland display connection.
     */
    explicit WaylandConnection(wl_display* display);

    /**
     * @brief Release registry objects after all windows are destroyed.
     */
    ~WaylandConnection() override;

    /**
     * @brief Check whether required native globals were advertised.
     * @return True for a usable desktop session.
     */
    [[nodiscard]] bool IsValid() const noexcept;

    /**
     * @brief Identify this native implementation.
     * @return Wayland backend kind.
     */
    [[nodiscard]] BackendKind GetKind() const noexcept override;

    /**
     * @brief Enumerate output snapshots from the Wayland registry.
     * @return Current outputs and display modes.
     */
    [[nodiscard]] std::vector<Screen> GetScreens() const override;

    /**
     * @brief Query the scale and refresh rate for a registered output.
     * @param output Borrowed output proxy.
     * @return Current output information, or an empty screen.
     */
    [[nodiscard]] Screen GetOutput(wl_output* output) const;

    /**
     * @brief Construct a native Wayland toplevel.
     * @param options Window properties.
     * @return Shared toplevel or null when construction fails.
     */
    [[nodiscard]] std::shared_ptr<Window> OpenWindow(const WindowOptions& options) override;

    /**
     * @brief Drop a closing window and cancel its pointer routing.
     * @param window Closing toplevel.
     */
    void Unregister(WaylandWindow* window) noexcept;

    /**
     * @brief Access the compositor background effect manager.
     * @return Connection-owned effect manager.
     */
    const WaylandBackgroundEffects& BackgroundEffects() const noexcept {
        return effects_;
    }

    /**
     * @brief Reapply registered window materials after compositor capabilities change.
     */
    void RefreshBackdrops();

    /**
     * @brief Install a cursor for the currently focused Wayland surface.
     * @param window Surface requesting the update.
     * @param cursor Portable style to publish to the compositor.
     */
    void SetPointerCursor(WaylandWindow* window, const Cursor& cursor);

    /**
     * @brief Read native protocol events using the Wayland prepare/read transaction.
     * @param timeout Maximum idle wait for input or queued output.
     * @return True while connected.
     */
    bool Pump(std::chrono::milliseconds timeout) override;

    /**
     * @brief Obtain the compositor global.
     * @return Compositor proxy borrowed for the runtime lifetime.
     */
    [[nodiscard]] wl_compositor* GetCompositor() const noexcept;

    /**
     * @brief Obtain the shared-memory global.
     * @return Shared-memory proxy borrowed for the runtime lifetime.
     */
    [[nodiscard]] wl_shm* GetShm() const noexcept;

    /**
     * @brief Optional layer-shell manager for borderless exclusive windows.
     * @return The current layer shell.
     */
    [[nodiscard]] wl_proxy* GetLayerShell() const noexcept {
        return layer_shell_;
    }

    /**
     * @brief Lazily initialize EGL on the Wayland connection.
     * @param angle True for the ANGLE provider.
     * @return Borrowed EGL display and its driver, or empty when unavailable.
     */
    [[nodiscard]] EglDisplay GetEglDisplay(bool angle);

    /**
     * @brief Borrow the native compositor connection for a Vulkan surface.
     * @return Wayland display valid for the lifetime of this connection.
     */
    [[nodiscard]] wl_display* GetNativeDisplay() const noexcept {
        return display_;
    }

    /**
     * @brief Obtain the xdg desktop shell global.
     * @return Shell proxy borrowed for the runtime lifetime.
     */
    [[nodiscard]] wl_proxy* GetShell() const noexcept;

    /**
     * @brief Obtain the optional native window decoration manager.
     * @return Borrowed proxy, or null on compositors without xdg-decoration.
     */
    [[nodiscard]] wl_proxy* GetDecorationManager() const noexcept;

    /**
     * @brief Borrow the optional compositor dialog manager.
     * @return Protocol proxy or null on compositors using client-side modal input policy only.
     */
    [[nodiscard]] wl_proxy* GetDialogManager() const noexcept {
        return dialog_manager_;
    }

    /**
     * @brief Obtain the optional per-surface scale manager.
     * @return Borrowed manager, or null when fractional scale is unavailable.
     */
    [[nodiscard]] wl_proxy* GetFractionalScaleManager() const noexcept {
        return fractional_scale_manager_;
    }

    /**
     * @brief Obtain the optional logical viewport manager.
     * @return Borrowed viewporter, or null when scaling is unavailable.
     */
    [[nodiscard]] wl_proxy* GetViewporter() const noexcept {
        return viewporter_;
    }

    /**
     * @brief Get the native keyboard and input protocol adapter.
     * @return Adapter borrowed for the connection lifetime.
     */
    [[nodiscard]] WaylandTextInput& GetTextInput() noexcept;

    /**
     * @brief Return the seat associated with dispatched pointer events.
     * @return Borrowed seat or null if the compositor has no active seat.
     */
    [[nodiscard]] wl_seat* GetSeat() const noexcept;

    /**
     * @brief Remember the surface and serial of the latest local user input.
     * @param surface Native surface that received the event.
     * @param serial Compositor-issued input serial.
     */
    void RecordActivationInput(wl_surface* surface, std::uint32_t serial) noexcept;

    /**
     * @brief Release a surface borrowed as activation input provenance.
     * @param surface Native surface being destroyed.
     */
    void ForgetActivationInput(wl_surface* surface) noexcept;

    /**
     * @brief Queue a token request with the compositor's optional activation manager.
     * @param listener Stable protocol listener table.
     * @param data Receiver that owns the returned proxy.
     * @return Owned token proxy, or null if activation is unavailable.
     */
    [[nodiscard]] wl_proxy* RequestActivation(void (**listener)(void), void* data);

    /**
     * @brief Ask the compositor to activate a target with an issued token.
     * @param target Live window surface.
     * @param token Borrowed activation token.
     */
    void Activate(wl_surface* target, const char* token);

    /**
     * @brief Access the clipboard adapter for the current Wayland seat.
     * @return Borrowed clipboard adapter.
     */
    [[nodiscard]] WaylandClipboard& Clipboard() noexcept;

private:

    /**
     * @brief Stores a bound output and the display details advertised by the compositor.
     */
    struct Output {
        /**
         * @brief Runtime notified when a new output mode is complete.
         */
        WaylandConnection* backend_ = nullptr;

        /**
         * @brief Owned wl_output proxy.
         */
        wl_output* proxy_ = nullptr;

        /**
         * @brief Latest advertised geometry, scale and refresh rate.
         */
        Screen state_;

        /**
         * @brief Whether the current mode is rotated by a quarter turn.
         */
        bool rotated_ = false;
    };

    /**
     * @brief Bind supported globals advertised by the compositor.
     * @param data Borrowed WaylandConnection.
     * @param registry Registry announcing this global.
     * @param id Registry global identifier.
     * @param interface Native interface name.
     * @param version Maximum supported interface version.
     */
    static void OnGlobal(
        void*         data,
        wl_registry*  registry,
        std::uint32_t id,
        const char*   interface,
        std::uint32_t version);

    /**
     * @brief Retire a global removed by the compositor.
     * @param data Borrowed WaylandConnection.
     * @param registry Native registry sending the notification.
     * @param id Registry global identifier.
     */
    static void OnRemove(void* data, wl_registry* registry, std::uint32_t id);

    /**
     * @brief Refresh the scale of every window after an output change.
     * @param removed Output proxy about to be removed, if any.
     */
    void UpdateWindows(wl_output* removed = nullptr);

    /**
     * @brief Owned display connection, released last.
     */
    wl_display* display_ = nullptr;

    /**
     * @brief Initialized graphics displays shared by native EGL windows.
     */
    DesktopEglDisplays egl_displays_;

    /**
     * @brief Owned registry used to discover desktop capabilities.
     */
    wl_registry* registry_ = nullptr;

    /**
     * @brief Owned compositor global used to create surfaces.
     */
    wl_compositor* compositor_ = nullptr;

    /**
     * @brief Registry of compositor protocols for background effects.
     */
    WaylandBackgroundEffects effects_{this, [](void* data) {
                                          static_cast<WaylandConnection*>(data)->RefreshBackdrops();
                                      }};

    /**
     * @brief Owned shared-memory global.
     */
    wl_shm* shm_ = nullptr;

    /**
     * @brief Owned xdg_wm_base global which creates desktop toplevel roles.
     */
    wl_proxy* shell_ = nullptr;

    /**
     * @brief Optional manager for compositor-owned window decorations.
     */
    wl_proxy* decoration_manager_ = nullptr;

    /**
     * @brief Bound v2 layer-shell global, used only for exclusive desktop overlays.
     */
    wl_proxy* layer_shell_ = nullptr;

    /**
     * @brief Owned optional fractional scale manager.
     */
    wl_proxy* fractional_scale_manager_ = nullptr;

    /**
     * @brief Registry identity of the current fractional scale manager.
     */
    std::uint32_t fractional_scale_manager_id_ = 0;

    /**
     * @brief Owned optional viewport manager.
     */
    wl_proxy* viewporter_ = nullptr;

    /**
     * @brief Registry identity of the current viewport manager.
     */
    std::uint32_t viewporter_id_ = 0;

    /**
     * @brief Optional xdg_activation_v1 proxy for compositor-managed activation.
     */
    wl_proxy* activation_manager_ = nullptr;

    /**
     * @brief Registry identity of the active activation manager binding.
     */
    std::uint32_t activation_manager_id_ = 0;

    /**
     * @brief Optional compositor dialog manager proxy.
     */
    wl_proxy* dialog_manager_ = nullptr;

    /**
     * @brief Registry identity of the bound dialog manager.
     */
    std::uint32_t dialog_manager_id_ = 0;

    /**
     * @brief Surface receiving the last recorded input, cleared before destruction.
     */
    wl_surface* activation_source_ = nullptr;

    /**
     * @brief Native serial that authorizes a user-driven activation request.
     */
    std::uint32_t activation_serial_ = 0;

    /**
     * @brief Native seat and pointer routing, if a seat is present.
     */
    std::unique_ptr<PointerState> pointer_;

    /**
     * @brief Keyboard layout and text-input-v3 state for the active seat.
     */
    std::unique_ptr<WaylandTextInput> input_;

    /**
     * @brief Clipboard protocol and nonblocking data transfers for this connection.
     */
    std::unique_ptr<WaylandClipboard> clipboard_;

    /**
     * @brief Output proxies indexed by their registry-global IDs.
     */
    std::map<std::uint32_t, Output> outputs_;

    /**
     * @brief Borrowed registered toplevel windows.
     */
    std::set<WaylandWindow*> windows_;

    /**
     * @brief Effective desktop preferences shared by the toplevel windows.
     */
    LinuxAppearance appearance_;

    /**
     * @brief True once the initial registry exchange succeeds.
     */
    bool connected_ = false;
};

}

#endif
