/**
 * @file file-uri-list.h
 * @brief Converts the freedesktop file drag format to native local paths.
 */

#ifndef NXR_UI_BACKEND_PLATFORM_LINUX_FILE_URI_LIST_H
#define NXR_UI_BACKEND_PLATFORM_LINUX_FILE_URI_LIST_H

#include <filesystem>
#include <string_view>
#include <vector>

namespace XOS::UI::Detail {

/**
 * @brief Decode local file URI lines from the X11 or Wayland desktop.
 * @param list Byte payload with percent-encoded paths and optional comment lines.
 * @return Local absolute paths in input order, excluding malformed or remote URIs.
 */
[[nodiscard]] std::vector<std::filesystem::path> ParseFileUriList(std::string_view list);

}

#endif
