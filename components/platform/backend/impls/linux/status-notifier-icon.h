/**
 * @file status-notifier-icon.h
 * @brief Converts local tray icons to the status notifier pixel format.
 */

#ifndef NXR_PLATFORM_BACKEND_LINUX_STATUS_NOTIFIER_ICON_H
#define NXR_PLATFORM_BACKEND_LINUX_STATUS_NOTIFIER_ICON_H

#if defined(NXR_PLATFORM_HAS_SYSTEM_TRAY)

#include "../../result.h"
#include "../../desktop/tray-animation.h"

#include <gio/gio.h>

#include <filesystem>
#include <memory>

namespace XOS::Platform::Internal {

/**
 * @brief Owns a strong reference to a D-Bus variant.
 */
using NotifierVariant = std::unique_ptr<GVariant, decltype(&g_variant_unref)>;

/**
 * @brief Encodes one local image as the status notifier's pixmap array.
 * @param path User-supplied local image, empty to use the desktop theme icon.
 * @return An owning pixmap array or a validation or decoding error.
 */
Result<NotifierVariant> ReadStatusNotifierIcon(const std::filesystem::path& path);

/**
 * @brief Snapshot the bounded ARGB frames once for subsequent icon changes.
 * @param art Immutable source artwork with an independently updated frame selector.
 * @return One owned pixmap array per frame or a validation error.
 */
Result<std::vector<NotifierVariant>> EncodeStatusNotifierFrames(const TrayAnimation& art);

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_HAS_SYSTEM_TRAY
#endif  // NXR_PLATFORM_BACKEND_LINUX_STATUS_NOTIFIER_ICON_H
