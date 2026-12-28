/**
 * @file platform.h
 * @brief Isolate desktop frame, entry point and graphics backend preferences.
 */

#ifndef APP_SR3D_PLATFORM_PLATFORM_H
#define APP_SR3D_PLATFORM_PLATFORM_H

#include "components/ui/backend/application.h"
#include "components/ui/backend/window-options.h"
#include <span>

namespace XOS::Sr3d::Detail {

/**
 * @brief Run the application until normal shutdown.
 * @return Process exit status.
 */
int Launch();

/**
 * @brief Resolve the current platform chrome.
 * @return True for client-drawn caption buttons.
 */
[[nodiscard]] bool UsesClientChrome() noexcept;
/**
 * @brief Fit a window to the first display.
 * @param app Application with display information.
 * @return Initial native options.
 */
[[nodiscard]] UI::WindowOptions MakeOptions(const UI::Application& app);
/**
 * @brief Return platform GPU devices in retry order.
 * @return A static backend list.
 */
[[nodiscard]] std::span<const UI::Win32GpuBackend> GraphicsBackends() noexcept;

}

#endif
