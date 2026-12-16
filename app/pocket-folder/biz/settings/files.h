/**
 * @file files.h
 * @brief Reads bounded settings and publishes complete replacements.
 */

#ifndef APP_POCKET_FOLDER_BIZ_SETTINGS_FILES_H
#define APP_POCKET_FOLDER_BIZ_SETTINGS_FILES_H

#include <filesystem>
#include <string>
#include <string_view>

namespace XOS::PocketFolder {

/**
 * @brief Convert a native filesystem path for UTF-8 desktop controls.
 * @param path Host path.
 * @return UTF-8 text preserving non-ASCII names.
 */
[[nodiscard]] inline std::string DisplayPath(const std::filesystem::path& path) {
    const auto bytes = path.u8string();
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

/**
 * @brief Convert an input field to a native path after Unicode validation.
 * @param text UTF-8 text.
 * @return Native path or an empty path for malformed input.
 */
[[nodiscard]] std::filesystem::path HostPath(std::string_view text);

/**
 * @brief Read a small configuration value, rejecting oversized or incomplete files.
 * @param path Input file.
 * @return Complete bytes or an empty value when unavailable.
 */
[[nodiscard]] std::string ReadSetting(const std::filesystem::path& path);

}  // namespace XOS::PocketFolder

#endif  // APP_POCKET_FOLDER_BIZ_SETTINGS_FILES_H
