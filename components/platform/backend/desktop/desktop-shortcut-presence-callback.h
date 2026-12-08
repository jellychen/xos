/**
 * @file desktop-shortcut-presence-callback.h
 * @brief Defines completion for a desktop shortcut presence query.
 */

#ifndef NXR_PLATFORM_BACKEND_DESKTOP_DESKTOP_SHORTCUT_PRESENCE_CALLBACK_H
#define NXR_PLATFORM_BACKEND_DESKTOP_DESKTOP_SHORTCUT_PRESENCE_CALLBACK_H

#include "../result.h"

#include <functional>

namespace XOS::Platform {

/**
 * @brief Receives true for an existing shortcut, false if absent, or a lookup error.
 */
using DesktopShortcutPresenceCallback = std::function<void(Result<bool>)>;

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_DESKTOP_DESKTOP_SHORTCUT_PRESENCE_CALLBACK_H
