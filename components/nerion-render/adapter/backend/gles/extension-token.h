/**
 * @file extension-token.h
 * @brief Match complete names in space-delimited graphics extension lists.
 */

#ifndef NXR_RENDER_ADAPTER_GLES_EXTENSION_TOKEN_H
#define NXR_RENDER_ADAPTER_GLES_EXTENSION_TOKEN_H

#include <string_view>

namespace XOS::Nerion::Detail {

/**
 * @brief Compare complete EGL or GLES extension tokens separated by spaces.
 * @param extensions Space-delimited extension list provided by the driver.
 * @param name Complete extension name to find.
 * @return Whether the driver advertised that exact extension.
 */
[[nodiscard]] inline bool HasExtensionToken(std::string_view extensions, std::string_view name) {
    while (!extensions.empty()) {
        const auto end = extensions.find(' ');
        if (extensions.substr(0, end) == name) {
            return true;
        }
        if (end == std::string_view::npos) {
            break;
        }
        extensions.remove_prefix(end + 1);
    }
    return false;
}

}  // namespace XOS::Nerion::Detail
#endif
