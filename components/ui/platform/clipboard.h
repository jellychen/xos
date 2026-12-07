/**
 * @file clipboard.h
 * @brief Shares the plain-text clipboard contract across desktop backends.
 */

#ifndef NXR_UI_PLATFORM_CLIPBOARD_H
#define NXR_UI_PLATFORM_CLIPBOARD_H

#include <cstddef>
#include <functional>
#include <optional>
#include <string>

namespace XOS::UI {

/**
 * @brief Receives one native clipboard result on the application UI thread.
 * @details A missing value denotes an unavailable or unsupported clipboard.
 */
using ClipboardTextCallback = std::function<void(std::optional<std::u16string>)>;

namespace Detail {

/**
 * @brief Maximum supported UTF-16 clipboard length, in code units.
 */
inline constexpr std::size_t kClipboardTextLimit = 1024 * 1024;

/**
 * @brief Maximum supported encoded clipboard length, including UTF-8 expansion.
 */
inline constexpr std::size_t kClipboardByteLimit = kClipboardTextLimit * 3;

}

}

#endif
