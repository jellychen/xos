/**
 * @file path.h
 * @brief Validates portable ROF path spellings.
 */

#ifndef NXR_ROF_DETAIL_PATH_H
#define NXR_ROF_DETAIL_PATH_H

#include <filesystem>
#include <string_view>

namespace XOS::Rof::Detail {

#if defined(_WIN32) && !defined(__CYGWIN__)
/** Check one output basename before passing it to Win32. */
[[nodiscard]] bool IsNativeName(std::string_view name);
#endif

/**
 * @brief Borrow native UTF-8 string storage as bytes for lookup.
 * @param path UTF-8 storage that outlives the returned view.
 * @return Byte view of the same UTF-8 path.
 */
[[nodiscard]] std::string_view Utf8Bytes(std::u8string_view path) noexcept;

/**
 * @brief Convert validated UTF-8 bytes to a native filesystem path.
 * @param path UTF-8 path spelling with forward slash separators.
 * @return Owned path in native encoding.
 */
[[nodiscard]] std::filesystem::path PathFromUtf8(std::string_view path);

/**
 * @brief Find the final name in a path that uses forward slashes.
 * @param path Relative or absolute virtual path.
 * @return Borrowed final component or an empty view for the root.
 */
[[nodiscard]] std::string_view BaseName(std::string_view path) noexcept;

/**
 * @brief Check a UTF-8 path made of slash-delimited ordinary components.
 * @param path Nonempty relative spelling. Backslashes, colons and NUL bytes are forbidden.
 * @return True when the path can be used as an archive entry or mount-relative name.
 */
[[nodiscard]] bool IsRelativePath(std::string_view path) noexcept;

/**
 * @brief Check whether a canonical native path lies inside a canonical directory.
 * @param directory Canonical root directory.
 * @param path Canonical candidate. The directory itself is included.
 * @return True when the directory components are an exact prefix.
 */
[[nodiscard]] bool ContainsPath(
    const std::filesystem::path& directory,
    const std::filesystem::path& path);

}  // namespace XOS::Rof::Detail

#endif  // NXR_ROF_DETAIL_PATH_H
