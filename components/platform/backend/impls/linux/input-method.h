/**
 * @file input-method.h
 * @brief Declares the Linux desktop input method reader and IBus notification endpoint.
 */

#ifndef NXR_PLATFORM_BACKEND_LINUX_INPUT_METHOD_H
#define NXR_PLATFORM_BACKEND_LINUX_INPUT_METHOD_H

#include "../../result.h"
#include "../../status/input-method-status.h"

#include <optional>

namespace XOS::Platform::Internal {

/**
 * @brief Checks whether the configured input framework has a local query helper.
 * @return True when the session can attempt an IBus or Fcitx 5 query.
 */
bool HasLinuxInputMethodProvider();

/**
 * @brief Reads the active engine from the desktop's IBus or Fcitx 5 service.
 * @return Provider-qualified engine identity or an availability or support error.
 */
Result<InputMethodStatus> ReadLinuxInputMethod();

/**
 * @brief Locates the local IBus notification endpoint when IBus is the active provider.
 * @return A Unix socket D-Bus address or no native event source.
 */
std::optional<std::string> LinuxIbusMonitoringAddress();

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_LINUX_INPUT_METHOD_H
