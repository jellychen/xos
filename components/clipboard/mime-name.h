/**
 * @file mime-name.h
 * @brief Shares validation for portable clipboard format names.
 */

#ifndef XOS_CLIPBOARD_MIME_NAME_H
#define XOS_CLIPBOARD_MIME_NAME_H

#include <string_view>

namespace XOS::Clipboard::Detail {

/**
 * @brief Validate a lowercase MIME type and subtype without parameters.
 * @param mime Borrowed format name.
 * @return True for a portable MIME name accepted by the clipboard API.
 */
[[nodiscard]] bool IsMimeName(std::string_view mime) noexcept;

}  // namespace XOS::Clipboard::Detail

#endif  // XOS_CLIPBOARD_MIME_NAME_H
