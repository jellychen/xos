/**
 * @file request.h
 * @brief Declares the small set of D-Bus calls needed for a private picker session.
 */

#ifndef XOS_FILE_SELECTOR_PLATFORM_PORTAL_REQUEST_H
#define XOS_FILE_SELECTOR_PLATFORM_PORTAL_REQUEST_H

#include "../native.h"

namespace XOS::FileSelector::Detail::Portal {

/**
 * @brief Well-known desktop portal service on the session bus.
 */
inline constexpr std::string_view kDesktop = "org.freedesktop.portal.Desktop";

/**
 * @brief Create a bus control method call.
 * @param serial Nonzero request serial.
 * @param method Bus method, either Hello or AddMatch.
 * @param rule Signal match expression, empty for Hello.
 * @return Owned wire message.
 * @throws std::bad_alloc If message storage cannot be allocated.
 */
[[nodiscard]] std::string
BusCall(unsigned serial, std::string_view method, std::string_view rule = {});

/**
 * @brief Read the chooser version before using the directory option.
 * @param serial Nonzero request serial.
 * @return Owned Properties.Get message.
 * @throws std::bad_alloc If message storage cannot be allocated.
 */
[[nodiscard]] std::string VersionCall(unsigned serial);

/**
 * @brief Encode one native file chooser request.
 * @param serial Nonzero request serial.
 * @param mode Validated item type and count.
 * @param options Borrowed, validated dialog settings.
 * @return Owned OpenFile message or an empty string for an oversized request.
 * @throws std::bad_alloc If message storage cannot be allocated.
 */
[[nodiscard]] std::string OpenCall(unsigned serial, Mode mode, const Options& options);

}

#endif
