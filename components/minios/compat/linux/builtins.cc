/**
 * @file builtins.cc
 * @brief Boot registration and runtime control of built-in platform drivers.
 */
#include "compat/linux/platform.h"
#include "compat/linux/bindings.h"
#include "compat/linux/include/linux/platform_device.h"
#include "kernel/console.h"
#include "kernel/text.h"

namespace XOS::MiniOS::Detail {

extern "C" platform_driver* const __platform_drivers[];
extern "C" platform_driver* const __platform_drivers_end[];

void InitializeLinuxDrivers() noexcept {
    for (auto entry = __platform_drivers; entry != __platform_drivers_end; ++entry) {
        if (platform_driver_register(*entry)) {
            WriteText("driver registration failed\n");
        }
    }
    InitializeLinuxBoard();
    RetryLinuxDrivers();
}

void ListLinuxDrivers() noexcept {
    for (auto entry = __platform_drivers; entry != __platform_drivers_end; ++entry) {
        auto* driver = *entry;
        WriteText(driver->driver.name);
        if (FindLinuxDriver(driver->driver.name) == driver) {
            WriteText(" loaded ");
            WriteNumber(LinuxBindingCount(driver));
        } else {
            WriteText(" unloaded");
        }
        WriteCharacter('\n');
    }
}

bool ControlLinuxDriver(const char* operation, const char* name) noexcept {
    if (MatchesText(operation, "retry") && !*name) {
        RetryLinuxDrivers();
        return true;
    }
    for (auto entry = __platform_drivers; entry != __platform_drivers_end; ++entry) {
        if (!MatchesText((*entry)->driver.name, name)) {
            continue;
        }
        if (MatchesText(operation, "load") && platform_driver_register(*entry) == 0) {
            RetryLinuxDrivers();
            return true;
        }
        if (MatchesText(operation, "unload") && FindLinuxDriver(name) == *entry) {
            platform_driver_unregister(*entry);
            return !FindLinuxDriver(name);
        }
        break;
    }
    return false;
}

}  // namespace XOS::MiniOS::Detail
