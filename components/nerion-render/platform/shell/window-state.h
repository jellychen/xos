/**
 * @file window-state.h
 * @brief Retains the native window and its GPU producer across application callbacks.
 */

#ifndef NXR_RENDER_PLATFORM_SHELL_WINDOW_STATE_H
#define NXR_RENDER_PLATFORM_SHELL_WINDOW_STATE_H

#include "window.h"
#include "../../../ui/backend/window.h"
#include "../../../ui/backend/screen.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Internal state shared by the public facade and a callback currently on the stack.
 * @details The window holds a weak reference to this state. An application may close the
 *          window or replace its callback while processing a frame.
 */
class DesktopWindowState final {
public:

    /**
     * @brief Retire the renderer before releasing the native window and application.
     */
    ~DesktopWindowState();

    /**
     * @brief Detach the presentation surface when the current submission has finished.
     */
    void RetireSurface() noexcept;

    /**
     * @brief Fit the requested size and place the window on its selected output.
     * @param origin Optional explicit desktop point. Otherwise use the active anchor or native
     * origin.
     * @param requirePosition Whether the caller needs the compositor to accept the position.
     * @return True when all requested changes were accepted.
     */
    [[nodiscard]] bool Place(std::optional<std::pair<int, int>> origin, bool requirePosition);

    /**
     * @brief Advance the application and submit its root exactly once for this window's tick.
     * @param tick Monotonic sample from the window's current display clock.
     */
    void Draw(UI::Window::Clock::time_point tick);

    /**
     * @brief Snapshot a native output while its display connection is live.
     * @param screen Output information supplied by the desktop backend.
     * @return Owned display name, bounds, scale and reported mode frequency.
     */
    [[nodiscard]] static DesktopScreen CopyScreen(const UI::Screen& screen);

    /**
     * @brief Shared native event dispatcher. All windows on this thread can use the same loop.
     */
    std::shared_ptr<UI::Application> app_;

    /**
     * @brief Native window owning the display subscription and presentation surface.
     */
    std::shared_ptr<UI::Window> window_;

    /**
     * @brief Sole GPU producer for the entire drawable.
     */
    std::unique_ptr<Isolated> renderer_;

    /**
     * @brief Immutable registration retained locally while an application callback runs.
     */
    std::shared_ptr<std::function<void(double)>> callback_;

    /**
     * @brief Requested logical size, preserved when a smaller monitor temporarily constrains it.
     */
    PixelSize desired_;

    /**
     * @brief Persistent alignment on the current output. Free placement clears the anchor.
     */
    std::optional<WindowAnchor> anchor_;

    /**
     * @brief Number of frames the renderer successfully submitted to this drawable.
     */
    std::uint64_t frames_{};

    /**
     * @brief Last frame failure, cleared by the next successful submission.
     */
    std::string error_;

private:

    /**
     * @brief First delivered display sample. Subsequent callbacks receive seconds since this tick.
     */
    std::optional<UI::Window::Clock::time_point> start_;

    /**
     * @brief Geometry revision already fitted; ordinary animation frames avoid output enumeration.
     */
    std::uint64_t checked_revision_{};

    /**
     * @brief Defers detachment when a scene painter closes the window from inside Render().
     */
    bool submitting_{};
};

}

#endif
