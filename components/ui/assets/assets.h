/**
 * @file assets.h
 * @brief Read UI resources from named directories and ROF archives.
 * @details Mounts are shared across threads. Use assets://a/b2.txt for the default
 * source and assets://abc:/a/b2.txt for a mount named abc. Unmount before reusing a name.
 * @code
 * using namespace XOS::UI::Assets;
 * if (MountDirectory("abc", "resources")) {
 *     auto text = ReadText("assets://abc:/a/b2.txt");
 *     auto removed = Unmount("abc");
 * }
 * @endcode
 */

#ifndef XOS_UI_ASSETS_ASSETS_H
#define XOS_UI_ASSETS_ASSETS_H

#include "common/types/result.h"

#include <cstdint>
#include <filesystem>
#include <limits>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace XOS::UI::Assets {

/**
 * @brief Owned result or a portable filesystem or archive error.
 */
template <class T>
using Result = Common::Result<T, std::error_code>;

/**
 * @brief Register a directory after resolving its absolute, canonical path.
 * @param name Case-sensitive UTF-8 mount name. Empty selects the default mount.
 * @param directory Existing local directory to expose as the mount root.
 * @return Success, or an invalid path, filesystem or duplicate mount error.
 */
[[nodiscard]] Result<void> MountDirectory(
    std::string_view             name,
    const std::filesystem::path& directory);

/**
 * @brief Use a local directory for unqualified assets:// references.
 * @param directory Existing local directory to expose as the mount root.
 * @return Success, or an invalid path, filesystem or duplicate mount error.
 */
[[nodiscard]] inline Result<void> MountDirectory(const std::filesystem::path& directory) {
    return MountDirectory({}, directory);
}

/**
 * @brief Open a ROF package once and retain its handle until the last reader finishes.
 * @param name Case-sensitive UTF-8 mount name. Empty selects the default mount.
 * @param archive Native path to the ROF package.
 * @return Success, a mount or archive error, or operation_not_supported without ROF.
 */
[[nodiscard]] Result<void> MountArchive(
    std::string_view             name,
    const std::filesystem::path& archive);

/**
 * @brief Use a ROF package for unqualified assets:// references.
 * @param archive Native path to the ROF package.
 * @return Success, a mount or archive error, or operation_not_supported without ROF.
 */
[[nodiscard]] inline Result<void> MountArchive(const std::filesystem::path& archive) {
    return MountArchive({}, archive);
}

/**
 * @brief Remove a mount from future lookups. Active reads retain their own source.
 * @param name Case-sensitive UTF-8 mount name. Empty selects the default mount.
 * @return Success, or no_such_file_or_directory if the name was absent.
 */
[[nodiscard]] Result<void> Unmount(std::string_view name = {});

/**
 * @brief Recognize the resource scheme before native path conversion.
 * @param value UTF-8 path or resource URL borrowed for this call.
 * @return True for the exact assets:// prefix, even if the mount is absent.
 */
[[nodiscard]] constexpr bool IsUrl(std::string_view value) noexcept {
    return value.starts_with("assets://");
}

/**
 * @brief Inspect native path characters without collapsing the scheme separators.
 * @param path Native path or assets:// resource URL.
 * @return True if the path starts with assets://.
 */
[[nodiscard]] bool IsAsset(const std::filesystem::path& path);

/**
 * @brief Convert a UTF-8 resource identifier to the platform path representation.
 * @param value UTF-8 path or resource URL borrowed for this call.
 * @return An owned path with the original separators.
 */
[[nodiscard]] std::filesystem::path FromUtf8(std::string_view value);

/**
 * @brief Encode a path for UI attributes without normalizing its separators.
 * @param path Native path or assets:// resource URL.
 * @return The path as an owned UTF-8 string.
 */
[[nodiscard]] std::string ToUtf8(const std::filesystem::path& path);

/**
 * @brief Join a relative reference to its document directory before opening it.
 * @param directory Base path of the document, or empty for an unresolved relative reference.
 * @param reference Native path or asset reference from the document.
 * @return The joined path, or the original absolute path or explicit asset URL.
 */
[[nodiscard]] std::filesystem::path Resolve(
    const std::filesystem::path& directory,
    const std::filesystem::path& reference);

/**
 * @brief Find the base directory for references inside a document.
 * @param path Native path or assets:// resource URL.
 * @return The native parent or the asset URL through its final separator.
 */
[[nodiscard]] std::filesystem::path Parent(const std::filesystem::path& path);

/**
 * @brief Query a native or mounted directory without reading file contents.
 * @param path Native path or assets:// resource URL.
 * @return True only when lookup succeeds and the entry is a directory.
 */
[[nodiscard]] bool IsDirectory(const std::filesystem::path& path);

/**
 * @brief Read a native file or a mounted resource into an owned byte buffer.
 * @param path Native path or assets:// resource URL.
 * @param maxBytes Maximum uncompressed byte count, inclusive.
 * @return Owned bytes, or a resolution, I/O, decompression or size limit error.
 */
[[nodiscard]] Result<std::vector<std::uint8_t>> ReadFile(
    const std::filesystem::path& path,
    std::size_t                  maxBytes = std::numeric_limits<std::size_t>::max());

/**
 * @brief Read text verbatim, preserving embedded NUL bytes and line endings.
 * @param path Native path or assets:// resource URL.
 * @param maxBytes Maximum uncompressed byte count, inclusive.
 * @return An owned byte string, or the underlying file read error.
 */
[[nodiscard]] Result<std::string> ReadText(
    const std::filesystem::path& path,
    std::size_t                  maxBytes = std::numeric_limits<std::size_t>::max());

}  // namespace XOS::UI::Assets

#endif  // XOS_UI_ASSETS_ASSETS_H
