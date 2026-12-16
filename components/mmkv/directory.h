/**
 * @file directory.h
 * @brief Declares platform-specific application directory lookup.
 */

#ifndef XOS_COMPONENTS_MMKV_DIRECTORY_H
#define XOS_COMPONENTS_MMKV_DIRECTORY_H

#include <filesystem>

namespace XOS::MMKV::Detail {

/**
 * @brief Locate a persistent per-application directory without creating files.
 * @return An absolute path, or an empty path if the host must supply the directory.
 * @throws std::filesystem::filesystem_error If executable path resolution fails.
 */
[[nodiscard]] std::filesystem::path DefaultDirectory();

}  // namespace XOS::MMKV::Detail

#endif
