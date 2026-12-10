/**
 * @file utf8.h
 * @brief Converts Windows kernel and account strings to UTF-8.
 */

#ifndef NXR_OS_BACKEND_WINDOWS_UTF8_H
#define NXR_OS_BACKEND_WINDOWS_UTF8_H

#include <limits>
#include <optional>
#include <string>
#include <string_view>

#include <windows.h>

namespace XOS::OS::Detail {

/**
 * @brief Convert native Windows text to UTF-8.
 * @param text Native Win32 wide text without its terminator.
 * @return Owned UTF-8 or an empty optional when the text cannot be converted.
 */
inline std::optional<std::string> Utf8(std::wstring_view text) {
    if (text.empty() || text.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        return std::nullopt;
    }
    const auto size   = static_cast<int>(text.size());
    const auto length = WideCharToMultiByte(
        CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), size, nullptr, 0, nullptr, nullptr);
    if (length <= 0) {
        return std::nullopt;
    }
    std::string value(static_cast<std::size_t>(length), '\0');
    if (WideCharToMultiByte(
            CP_UTF8,
            WC_ERR_INVALID_CHARS,
            text.data(),
            size,
            value.data(),
            length,
            nullptr,
            nullptr) != length) {
        return std::nullopt;
    }
    return value;
}

}  // namespace XOS::OS::Detail

#endif  // NXR_OS_BACKEND_WINDOWS_UTF8_H
