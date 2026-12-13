/**
 * @file platform-bus.cc
 * @brief Static early-boot storage available before the page allocator.
 */

#include "drivers/platform-bus.h"

#include "arch/platform.h"

namespace XOS::MiniOS::Detail {

namespace {

/**
 * @brief Board registry and permanent console binding.
 */
constinit DriverBus g_platform{};
constinit Device    g_console{};

}  // namespace

/**
 * @brief Accesses the boot bus.
 * @return Stable platform registry.
 */
DriverBus& PlatformBus() noexcept {
    return g_platform;
}

/**
 * @brief Initializes the mandatory UART before any diagnostics.
 * @param driver Board UART driver.
 * @param resource Serial hardware wiring.
 */
void BindConsole(const Driver& driver, const DeviceResource& resource) noexcept {
    if (!g_platform.Register(driver) || !g_platform.Add(g_console, resource) ||
        g_console.Owner() != &driver) {
        HaltCpu();
    }
}

/**
 * @brief Services the unique board console interrupt.
 */
void DispatchConsole() noexcept {
    g_console.Dispatch();
}

}  // namespace XOS::MiniOS::Detail
