/**
 * @file keys.h
 * @brief Declares native-to-portable physical key translation.
 */

#ifndef NXR_HOOKER_BACKEND_KEYS_H
#define NXR_HOOKER_BACKEND_KEYS_H

#include "../key.h"

#include <string_view>

namespace XOS::Hooker::Detail {

/**
 * @brief Identify a physical key from a Win32 set-1 scan code.
 * @param scan Low byte of the make code.
 * @param extended True for scan codes with the E0 prefix.
 * @return Portable physical position or UNKNOWN.
 */
[[nodiscard]] Key TranslateScanCode(std::uint32_t scan, bool extended) noexcept;

/**
 * @brief Identify a physical key from a Quartz virtual key code.
 * @param code Quartz key code independent of the current layout.
 * @return Portable physical position or UNKNOWN.
 */
[[nodiscard]] Key TranslateQuartzKey(std::uint32_t code) noexcept;

/**
 * @brief Identify a physical key from an XKB key name.
 * @param name Borrowed key name with zero padding removed.
 * @return Portable physical position or UNKNOWN.
 */
[[nodiscard]] Key TranslateXkbName(std::string_view name) noexcept;

}  // namespace XOS::Hooker::Detail

#endif  // NXR_HOOKER_BACKEND_KEYS_H
