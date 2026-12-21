/**
 * @file desktop-backend.h
 * @brief Defines the internal native desktop runtime contract.
 */

#ifndef NXR_UI_BACKEND_PLATFORM_DESKTOP_BACKEND_H
#define NXR_UI_BACKEND_PLATFORM_DESKTOP_BACKEND_H

#include "backend/backend-kind.h"
#include "backend/screen.h"

#include <chrono>
#include <functional>
#include <memory>
#include <vector>

namespace XOS::UI {

class Window;
struct WindowOptions;

namespace Detail {

/**
 * @brief Owns one host connection and dispatches its events on the main thread.
 */
class DesktopBackend {
public:

    /**
     * @brief Release native state after all of its windows close.
     */
    virtual ~DesktopBackend() = default;

    /**
     * @brief Report the concrete display system in use.
     * @return Active backend identifier.
     */
    [[nodiscard]] virtual BackendKind GetKind() const noexcept = 0;

    /**
     * @brief Enumerate the current outputs.
     * @return Snapshots of connected outputs.
     */
    [[nodiscard]] virtual std::vector<Screen> GetScreens() const = 0;

    /**
     * @brief Create a native top-level window.
     * @param options Initial properties.
     * @return Owned window, or null if native creation fails.
     */
    [[nodiscard]] virtual std::shared_ptr<Window> OpenWindow(const WindowOptions& options) = 0;

    /**
     * @brief Wait for native events and dispatch a bounded batch.
     * @param timeout Maximum wait, zero to poll.
     * @return False if the display connection has closed or requested application exit.
     */
    [[nodiscard]] virtual bool Pump(std::chrono::milliseconds timeout) = 0;

    /**
     * @brief Register application work with an integrated host loop, where available.
     * @param callback Work dispatcher, borrowed through the application's lifetime.
     */
    virtual void SetWorkHandler(std::function<void()> /*callback*/) {
    }

    /**
     * @brief Schedule application work on an integrated host loop, where available.
     * @param due Earliest steady-clock dispatch time.
     */
    virtual void ScheduleWork(std::chrono::steady_clock::time_point /*due*/) noexcept {
    }

    /**
     * @brief Drive the integrated native host loop when supported.
     * @return True if the backend handled the run.
     */
    virtual bool RunHostLoop() {
        return false;
    }

    /**
     * @brief Stop the integrated native host loop if it is running.
     */
    virtual void StopHostLoop() noexcept {
    }
};

/**
 * @brief Construct the host backend selected by the caller.
 * @param kind Requested backend or automatic detection.
 * @return Owned runtime, or null when the requested display is unavailable.
 */
[[nodiscard]] std::unique_ptr<DesktopBackend> CreateDesktopBackend(BackendKind kind);

}
}

#endif
