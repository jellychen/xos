/**
 * @file files.cc
 * @brief Keeps language and license data independent of volume contents.
 */

#include "files.h"
#include <common/strings/utf8.h>
#include <fstream>
#include <algorithm>

namespace XOS::PocketFolder {

/**
 * @brief Convert an input field to a native path after Unicode validation.
 * @param text UTF-8 text.
 * @return Native path or an empty path for malformed input.
 */
std::filesystem::path HostPath(std::string_view text) {
    if (!Common::IsValidUtf8(text) || text.find('\0') != text.npos) {
        return {};
    }
    std::u8string value(text.size(), u8'\0');
    std::copy(text.begin(), text.end(), value.begin());
    return std::filesystem::path(value);
}

/**
 * @brief Read a small configuration value, rejecting oversized or incomplete files.
 * @param path Input file.
 * @return Complete bytes or an empty value when unavailable.
 */
std::string ReadSetting(const std::filesystem::path& path) {
    std::ifstream stream(path, std::ios::binary | std::ios::ate);
    const auto    size = stream.tellg();
    if (size <= 0 || size > 16384) {
        return {};
    }

    std::string result(static_cast<std::size_t>(size), '\0');
    stream.seekg(0);
    return stream.read(result.data(), size) ? result : std::string{};
}

}  // namespace XOS::PocketFolder
