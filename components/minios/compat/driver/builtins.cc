/**
 * @file builtins.cc
 * @brief Boot registration and runtime control of built-in platform drivers.
 */

#include "compat/driver/platform.h"
#include "compat/driver/bindings.h"
#include "compat/driver/include/driver/platform_device.h"
#include "kernel/console.h"
#include "kernel/text.h"
#if MINIOS_MODULE_driver_modules && defined(__aarch64__)
#include "drivers/module.h"
#endif

namespace XOS::MiniOS::Detail {

extern "C" platform_driver* const __platform_drivers[];
extern "C" platform_driver* const __platform_drivers_end[];

void InitializeCompatDrivers() noexcept {
    for (auto entry = __platform_drivers; entry != __platform_drivers_end; ++entry) {
        if (platform_driver_register(*entry)) {
            WriteText("driver registration failed\n");
        }
    }
    InitializeCompatBoard();
    RetryCompatDrivers();
}

void ListCompatDrivers() noexcept {
#if MINIOS_MODULE_driver_modules && defined(__aarch64__)
    if (const char* name = LoadedDriver()) {
        WriteText(name);
        WriteText(" dynamic ");
        WriteNumber(CompatBindingCount(FindCompatDriver(name)));
        WriteCharacter('\n');
    }
#endif
    for (auto entry = __platform_drivers; entry != __platform_drivers_end; ++entry) {
        auto* driver = *entry;
        WriteText(driver->driver.name);
        if (FindCompatDriver(driver->driver.name) == driver) {
            WriteText(" loaded ");
            WriteNumber(CompatBindingCount(driver));
        } else {
            WriteText(" unloaded");
        }
        WriteCharacter('\n');
    }
}

bool ControlCompatDriver(const char* operation, const char* name) noexcept {
#if MINIOS_MODULE_driver_modules && defined(__aarch64__)
    if (MatchesText(operation, "insert")) {
        return LoadDriver(name) == 0;
    }
    if (MatchesText(operation, "unload") && LoadedDriver() && MatchesText(name, LoadedDriver())) {
        return UnloadDriver(name) == 0;
    }
#endif
    if (MatchesText(operation, "retry") && !*name) {
        RetryCompatDrivers();
        return true;
    }
    for (auto entry = __platform_drivers; entry != __platform_drivers_end; ++entry) {
        if (!MatchesText((*entry)->driver.name, name)) {
            continue;
        }
        if (MatchesText(operation, "load") && platform_driver_register(*entry) == 0) {
            RetryCompatDrivers();
            return true;
        }
        if (MatchesText(operation, "unload") && FindCompatDriver(name) == *entry) {
            platform_driver_unregister(*entry);
            return !FindCompatDriver(name);
        }
        break;
    }

    return false;
}

}  // namespace XOS::MiniOS::Detail
