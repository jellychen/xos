/**
 * @file global-shortcut.h
 * @brief Describes a specific system-wide keyboard shortcut.
 */

#ifndef NXR_PLATFORM_BACKEND_DESKTOP_GLOBAL_SHORTCUT_H
#define NXR_PLATFORM_BACKEND_DESKTOP_GLOBAL_SHORTCUT_H

#include "shortcut-kind.h"

namespace XOS::Platform {

/**
 * @brief Identifies the exact key combination to register with the operating system.
 */
struct GlobalShortcut {
    /**
     * @brief Main shortcut key.
     */
    ShortcutKey key_;
    /**
     * @brief Required modifiers.
     */
    ShortcutModifier modifiers_ = ShortcutModifier::NONE;
};

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_DESKTOP_GLOBAL_SHORTCUT_H
