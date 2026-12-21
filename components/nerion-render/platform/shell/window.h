/**
 * @file window.h
 * @brief A renderer-owned, borderless desktop window driven by its own output clock.
 */

#ifndef NXR_RENDER_PLATFORM_SHELL_WINDOW_H
#define NXR_RENDER_PLATFORM_SHELL_WINDOW_H

#include "screen.h"
#include "window-options.h"
#include "../../isolated.h"

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace XOS::UI {

class Application;
}

namespace XOS::Nerion::Detail {

class DesktopWindowState;
}

namespace XOS::Nerion {

/**
 * @brief Create and operate this window on the native event thread.
 * @code
 * DesktopWindow window;
 * window.Renderer().CreateSceneView(scene, camera);
 * window.RequestRenderNextFrame();
 * window.Run();
 * @endcode
 */
class DesktopWindow final {
public:

    /**
     * @brief Create a transparent native window and attach its exclusive renderer.
     * @param options Initial logical size, placement and backend selection.
     * @param app Optional event dispatcher shared with the host. An empty handle reuses the thread
     * dispatcher.
     * @throws std::runtime_error If the desktop, native window or graphics device cannot be opened.
     */
    explicit DesktopWindow(
        const DesktopWindowOptions&      options = {},
        std::shared_ptr<UI::Application> app     = {});

    /**
     * @brief Close the window before releasing its event registration and presentation target.
     */
    ~DesktopWindow();

    /**
     * @brief A native window has a single facade.
     * @param other Window owning its display registration.
     */
    DesktopWindow(const DesktopWindow& other) = delete;

    /**
     * @brief Assignment cannot transfer a live display registration.
     * @param other Window owning its display registration.
     * @return Copy assignment is disabled.
     */
    DesktopWindow& operator=(const DesktopWindow& other) = delete;

    /**
     * @brief Access the renderer to populate or edit the window's view tree.
     * @return Borrowed renderer valid for the lifetime of this window.
     */
    [[nodiscard]] Isolated& Renderer() const noexcept;

    /**
     * @brief Coalesce paint requests until the next tick from the window's current display.
     */
    void RequestRenderNextFrame() noexcept;

    /**
     * @brief Replace the registration invoked immediately before a requested display frame.
     * @param callback UI-thread callback receiving display seconds since the first frame. Pass an
     * empty function to remove it.
     */
    void SetFrameCallback(std::function<void(double)> callback);

    /**
     * @brief Resize the borderless client, fitting both edges on its output.
     * @param width Requested logical width in points, from 1 through 16384.
     * @param height Requested logical height in points, from 1 through 16384.
     * @return True when the native shell accepts the fitted size.
     */
    [[nodiscard]] bool SetSize(int width, int height);

    /**
     * @brief Move the client and release its previous anchor after a successful move.
     * @param x Requested left edge in native desktop coordinates.
     * @param y Requested top edge in native desktop coordinates.
     * @return True when the compositor accepts the fitted position.
     */
    [[nodiscard]] bool SetPosition(int x, int y);

    /**
     * @brief Keep the window aligned to a point on its current output across geometry changes.
     * @param anchor Corner, edge midpoint or center of the output.
     * @return True when the compositor accepts the placement.
     */
    [[nodiscard]] bool SetAnchor(WindowAnchor anchor);

    /**
     * @brief Request a one-time raise subject to the window manager's activation policy.
     * @return True when the native backend accepts the request.
     */
    [[nodiscard]] bool BringToTop();

    /**
     * @brief Change the persistent stacking preference for the native window.
     * @param enabled Whether the window should stay above ordinary windows.
     * @return True when the native backend accepts the request.
     */
    [[nodiscard]] bool SetAlwaysOnTop(bool enabled);

    /**
     * @brief Read the current drawable extent for sizing GPU attachments.
     * @return Physical pixel dimensions, which may be zero while minimized.
     */
    [[nodiscard]] PixelSize GetFramebufferSize() const noexcept;

    /**
     * @brief Read the logical dimensions used for layout.
     * @return Client width and height in points.
     */
    [[nodiscard]] std::pair<float, float> GetSize() const noexcept;

    /**
     * @brief Read the top-left corner of the native client.
     * @return Desktop coordinates, or an empty value when the window system withholds its position.
     */
    [[nodiscard]] std::optional<std::pair<int, int>> GetPosition() const noexcept;

    /**
     * @brief Match the window's current native output with the current display list.
     * @return An owned screen snapshot, or an empty value during disconnect or before mapping.
     */
    [[nodiscard]] std::optional<DesktopScreen> GetScreen() const;

    /**
     * @brief Capture the connected displays for screen selection and placement.
     * @return Owned snapshots in the native desktop coordinate system.
     */
    [[nodiscard]] std::vector<DesktopScreen> GetScreens() const;

    /**
     * @brief Read the number of successful submissions from this window.
     * @return Submitted frame count since construction.
     */
    [[nodiscard]] std::uint64_t GetFrameCount() const noexcept;

    /**
     * @brief Inspect the most recent error reported while producing a frame.
     * @return Borrowed diagnostic, empty after successful rendering.
     */
    [[nodiscard]] const std::string& GetLastError() const noexcept;

    /**
     * @brief Dispatch native events for all windows sharing the application.
     * @param maxWait Maximum idle wait before returning control to the caller.
     * @return True while this window and its event dispatcher remain active.
     */
    bool Pump(std::chrono::milliseconds maxWait = {});

    /**
     * @brief Dispatch native events on the creating thread until the window or its application
     * closes.
     */
    void Run();

    /**
     * @brief Check whether native teardown has been requested.
     * @return True once the window starts closing.
     */
    [[nodiscard]] bool IsClosed() const noexcept;

    /**
     * @brief Stop scheduling frames and release the presentation surface before native teardown.
     */
    void Close() noexcept;

private:

    /**
     * @brief Owned registration, device and window.
     */
    std::shared_ptr<Detail::DesktopWindowState> state_;
};

}

#endif
