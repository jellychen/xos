/**
 * @file display-status.cc
 * @brief Reads and controls brightness on the available Windows monitor interfaces.
 */

#include "observation.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "status-error.h"

#include <highlevelmonitorconfigurationapi.h>
#include <physicalmonitorenumerationapi.h>

#include <cmath>
#include <vector>

namespace XOS::Platform::Internal {

class PhysicalDisplays {
public:

    /**
     * @brief Enumerates the physical monitors attached to the primary Windows display.
     */
    PhysicalDisplays() {
        const auto primary = MonitorFromPoint(POINT{}, MONITOR_DEFAULTTOPRIMARY);
        DWORD      count   = 0;
        if (primary && GetNumberOfPhysicalMonitorsFromHMONITOR(primary, &count) && count > 0) {
            monitors_.resize(count);
            if (!GetPhysicalMonitorsFromHMONITOR(primary, count, monitors_.data())) {
                monitors_.clear();
            }
        }
    }

    /**
     * @brief Releases every acquired physical monitor handle.
     */
    ~PhysicalDisplays() {
        for (const auto& display : monitors_) {
            DestroyPhysicalMonitor(display.hPhysicalMonitor);
        }
    }

    std::vector<PHYSICAL_MONITOR> monitors_;
};

struct BrightnessReading {
    const PHYSICAL_MONITOR* monitor_;
    DWORD                   min_;
    DWORD                   current_;
    DWORD                   max_;
};

/**
 * @brief Finds a supported physical monitor and its reported brightness range.
 * @param displays Physical display handles retained while brightness is read.
 * @return Brightness reading for a supported physical monitor, if present.
 */
std::optional<BrightnessReading> ReadBrightness(const PhysicalDisplays& displays) {
    for (const auto& display : displays.monitors_) {
        BrightnessReading reading{&display, 0, 0, 0};
        if (GetMonitorBrightness(
                display.hPhysicalMonitor, &reading.min_, &reading.current_, &reading.max_) &&
            reading.max_ > reading.min_ && reading.current_ >= reading.min_ &&
            reading.current_ <= reading.max_) {
            return reading;
        }
    }
    return std::nullopt;
}

/**
 * @brief Reads DDC display brightness with a WMI fallback for an integrated panel.
 * @return Display state or an error obtaining it.
 */
Result<DisplayStatus> WindowsDisplay() {
    const PhysicalDisplays displays;
    const auto             brightness = ReadBrightness(displays);
    if (!brightness) {
        return ReadWindowsWmiBrightness();
    }
    return DisplayStatus{
        ValidPercent(std::lround(
            (brightness->current_ - brightness->min_) * 100.0 /
            (brightness->max_ - brightness->min_))),
        WindowsStatusUtf8(brightness->monitor_->szPhysicalMonitorDescription),
        false};
}

/**
 * @brief Scales the portable percentage to the primary monitor’s reported range.
 * @param percent Requested level in the inclusive range 0 through 100.
 * @return Success if the requested operation was accepted, or an error describing why it failed.
 */
ActionResult WindowsSetBrightness(int percent) {
    const PhysicalDisplays displays;
    const auto             brightness = ReadBrightness(displays);
    if (!brightness) {
        return Unavailable("The primary display exposes no Windows monitor brightness control");
    }
    const auto value =
        brightness->min_ +
        static_cast<DWORD>(std::llround((brightness->max_ - brightness->min_) * (percent / 100.0)));
    if (!SetMonitorBrightness(brightness->monitor_->hPhysicalMonitor, value)) {
        return WindowsStatusError(GetLastError());
    }
    return std::monostate{};
}

/**
 * @brief Checks whether an attached monitor supports reading its brightness range.
 * @return Current service availability, including permission or support limits.
 */
Availability WindowsBrightnessControl() {
    const PhysicalDisplays displays;
    return ReadBrightness(displays) ? Availability::AVAILABLE : Availability::UNAVAILABLE;
}

}  // namespace XOS::Platform::Internal
