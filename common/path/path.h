/**
 * @file path.h
 * @brief Provides host path operations corresponding to Python's os.path.
 */

#ifndef COMMON_PATH_PATH_H
#define COMMON_PATH_PATH_H

#include "../types/result.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <initializer_list>
#include <iterator>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>
#include <vector>

namespace XOS::Common::Path {

/**
 * @brief Borrows a path argument for the duration of a call.
 * @details Narrow strings use UTF-8 on Windows and filesystem bytes on POSIX. Keep the original
 *          string or native path alive whenever this view is used.
 */
class PathView final {
public:

    /**
     * @brief Borrow path text.
     * @param text Text valid for the duration of the call.
     */
    PathView(std::string_view text) noexcept : text_(text) {
    }

    /**
     * @brief Borrow a null-terminated path string.
     * @param text Path string, or null for the empty spelling.
     */
    PathView(const char* text) noexcept
        : PathView(text ? std::string_view(text) : std::string_view{}) {
    }

    /**
     * @brief Borrow an owned path string without copying it.
     * @param text Source string.
     */
    PathView(const std::string& text) noexcept : PathView(std::string_view(text)) {
    }

    /**
     * @brief Borrow a native filesystem path without copying it.
     * @param path Source path.
     */
    PathView(const std::filesystem::path& path) noexcept : native_(&path) {
    }

    /**
     * @brief Retrieve the native argument, when supplied.
     * @return Borrowed native path or null for a text argument.
     */
    [[nodiscard]] const std::filesystem::path* GetNativePath() const noexcept {
        return native_;
    }

    /**
     * @brief Retrieve the narrow argument.
     * @return Borrowed path text or an empty view for a native argument.
     */
    [[nodiscard]] std::string_view GetText() const noexcept {
        return text_;
    }

private:

    /**
     * @brief Borrowed text, or empty when a native path was supplied.
     */
    std::string_view text_;

    /**
     * @brief Borrowed native path, or null when text was supplied.
     */
    const std::filesystem::path* native_ = nullptr;
};

/**
 * @brief Metadata and identity captured by Stat(), for comparison with SameStat().
 */
struct FileStat {
    /**
     * @brief Native type of the resolved entry.
     */
    std::filesystem::file_type type_ = std::filesystem::file_type::unknown;

    /**
     * @brief Device identifier and full file identifier, with two words for the latter.
     */
    std::array<std::uint64_t, 3> identity_{};

    /**
     * @brief File size in bytes.
     */
    std::uintmax_t size_ = 0;

    /**
     * @brief Access and modification times and POSIX status change or Windows creation time,
     *        all in seconds since the Unix epoch.
     */
    double access_time_ = 0;

    /**
     * @brief Last content modification time in seconds since the Unix epoch.
     */
    double modification_time_ = 0;

    /**
     * @brief Metadata change time on POSIX or creation time on Windows, in Unix seconds.
     */
    double change_time_ = 0;
};

/**
 * @brief Controls which filesystem errors RealPath() may ignore.
 */
enum class RealPathMode {
    /**
     * @brief Resolve possible components and preserve the remainder after failed queries.
     */
    BEST_EFFORT,
    /**
     * @brief Require every component to resolve.
     */
    REQUIRE_EXISTING,
    /**
     * @brief Permit missing components and report other errors.
     */
    ALLOW_MISSING,
};

/**
 * @brief Result of a path computation or filesystem query.
 */
template <class T>
using PathResult = XOS::Common::Result<T, std::error_code>;

/**
 * @brief Owned results of Split(), SplitDrive() and SplitExt().
 */
using Parts = std::pair<std::string, std::string>;

/**
 * @brief Owned drive, root and tail returned by SplitRoot().
 */
using RootParts = std::array<std::string, 3>;

/**
 * @brief Split directory and final component. A trailing separator gives an empty final component.
 * @param path Borrowed path.
 * @return Directory and final component.
 */
[[nodiscard]] Parts Split(PathView path);

/**
 * @brief Separate a Windows drive, UNC share or device prefix.
 * @param path Borrowed path.
 * @return Drive and remainder. The drive is empty on POSIX.
 */
[[nodiscard]] Parts SplitDrive(PathView path);

/**
 * @brief Separate drive, root separator and remaining path.
 * @param path Borrowed path.
 * @return Drive, root and tail that concatenate to the original spelling.
 */
[[nodiscard]] RootParts SplitRoot(PathView path);

/**
 * @brief Split off the last extension, preserving leading dots in the filename stem.
 * @param path Borrowed path.
 * @return Stem path and extension including the dot, or an empty extension.
 */
[[nodiscard]] Parts SplitExt(PathView path);

/**
 * @brief Get the final path component.
 * @param path Borrowed path.
 * @return Final component, empty on a trailing separator.
 */
[[nodiscard]] std::string BaseName(PathView path);

/**
 * @brief Get the directory portion of a path.
 * @param path Borrowed path.
 * @return Directory, preserving a root and removing trailing separators from other directories.
 */
[[nodiscard]] std::string DirName(PathView path);

/**
 * @brief Join path parts using the host's drive and separator rules.
 * @param first First path segment.
 * @param rest Additional segments in order.
 * @return Joined path, preserving an explicitly empty last segment where applicable.
 */
[[nodiscard]] std::string Join(PathView first, std::span<const PathView> rest);

/**
 * @brief Join a path and any number of borrowed path segments.
 * @tparam Paths Types convertible to PathView.
 * @param first First path segment.
 * @param rest Additional segments in order.
 * @return Joined path.
 */
template <class... Paths>
    requires((std::is_convertible_v<const Paths&, PathView>) && ...)
[[nodiscard]] std::string Join(PathView first, const Paths&... rest) {
    const std::array<PathView, sizeof...(rest)> paths{rest...};
    return Join(first, std::span<const PathView>(paths));
}

/**
 * @brief Check whether a path contains an absolute root.
 * @param path Borrowed path.
 * @return True for an absolute path under host rules.
 */
[[nodiscard]] bool IsAbs(PathView path);

/**
 * @brief Collapse redundant separators, dot components and lexical parents.
 * @param path Borrowed path.
 * @return Normalized spelling, or "." for an empty relative path.
 */
[[nodiscard]] std::string NormPath(PathView path);

/**
 * @brief Normalize path case and separators on Windows.
 * @param path Borrowed path.
 * @return Platform-normalized spelling. POSIX spelling is preserved.
 */
[[nodiscard]] std::string NormCase(PathView path);

/**
 * @brief Make a path absolute using the current directory or Windows drive directory.
 * @param path Borrowed path. Empty uses the current directory.
 * @return Normalized absolute path or an error.
 */
[[nodiscard]] PathResult<std::string> AbsPath(PathView path);

/**
 * @brief Compute a relative path without checking whether the paths exist.
 * @param path Nonempty destination.
 * @param start Starting directory, defaulting to the current directory.
 * @return Relative path, invalid_argument for an empty destination or cross_device_link for
 *         different drives.
 */
[[nodiscard]] PathResult<std::string> RelPath(PathView path, PathView start = ".");

/**
 * @brief Find the longest common sequence of path components.
 * @param paths Nonempty set of borrowed paths.
 * @return Common path, invalid_argument for empty input or mismatched roots, or cross_device_link
 *         for different drives.
 */
[[nodiscard]] PathResult<std::string> CommonPath(std::span<const PathView> paths);

/**
 * @brief Find the longest common text prefix.
 * @param paths Borrowed path strings.
 * @return Common text prefix, which may end inside a path component.
 * @details Complete UTF-8 scalars are kept intact. Malformed filesystem bytes
 *          are compared individually.
 * @warning This function cannot establish filesystem containment.
 */
[[nodiscard]] std::string CommonPrefix(std::span<const PathView> paths);

/**
 * @brief Accept heterogeneous paths in a braced list.
 * @param paths Borrowed paths.
 * @return Common path or an error.
 */
[[nodiscard]] inline PathResult<std::string> CommonPath(std::initializer_list<PathView> paths) {
    return CommonPath(std::span<const PathView>(paths.begin(), paths.size()));
}

/**
 * @brief Accept heterogeneous paths in a braced list.
 * @param paths Borrowed paths.
 * @return Common text prefix.
 */
[[nodiscard]] inline std::string CommonPrefix(std::initializer_list<PathView> paths) {
    return CommonPrefix(std::span<const PathView>(paths.begin(), paths.size()));
}

/**
 * @brief Find a common path across a collection such as a vector of strings or paths.
 * @tparam Range Iterable whose elements can be borrowed as PathView.
 * @param paths Borrowed collection.
 * @return Common path or an error.
 */
template <class Range>
    requires requires(const Range& paths) {
        PathView(*std::begin(paths));
        std::end(paths);
        requires std::is_lvalue_reference_v<decltype(*std::begin(paths))>;
    }
[[nodiscard]] PathResult<std::string> CommonPath(const Range& paths) {
    std::vector<PathView> views;
    for (const auto& path : paths) {
        views.emplace_back(path);
    }
    return CommonPath(std::span<const PathView>(views));
}

/**
 * @brief Find a common text prefix across a collection of paths.
 * @tparam Range Iterable whose elements can be borrowed as PathView.
 * @param paths Borrowed collection.
 * @return Common text prefix.
 */
template <class Range>
    requires requires(const Range& paths) {
        PathView(*std::begin(paths));
        std::end(paths);
        requires std::is_lvalue_reference_v<decltype(*std::begin(paths))>;
    }
[[nodiscard]] std::string CommonPrefix(const Range& paths) {
    std::vector<PathView> views;
    for (const auto& path : paths) {
        views.emplace_back(path);
    }
    return CommonPrefix(std::span<const PathView>(views));
}

/**
 * @brief Expand an initial tilde or tilde-user using host account conventions.
 * @param path Borrowed path.
 * @return Expanded path or the original spelling if no home could be determined.
 */
[[nodiscard]] std::string ExpandUser(PathView path);

/**
 * @brief Expand environment references in a single pass.
 * @param path Borrowed path.
 * @return Expanded text, preserving unknown or incomplete references.
 */
[[nodiscard]] std::string ExpandVars(PathView path);

/**
 * @brief Resolve symbolic links against the filesystem.
 * @param path Borrowed path.
 * @param mode Determines which filesystem errors may be ignored.
 * @return Absolute resolved path or an error.
 * @details A resolution cycle or exhausted link expansion budget returns
 *          std::errc::too_many_symbolic_link_levels in strict modes. Best effort
 *          preserves the unresolved spelling when it cannot follow another link.
 */
[[nodiscard]] PathResult<std::string> RealPath(
    PathView     path,
    RealPathMode mode = RealPathMode::BEST_EFFORT);

/**
 * @brief Select strict resolution with the same boolean convention as Python.
 * @param path Borrowed path.
 * @param strict True to report every filesystem error.
 * @return Resolved path or a filesystem error.
 */
[[nodiscard]] inline PathResult<std::string> RealPath(PathView path, bool strict) {
    return RealPath(path, strict ? RealPathMode::REQUIRE_EXISTING : RealPathMode::BEST_EFFORT);
}

/**
 * @brief Query metadata and identity, following symbolic links.
 * @param path Borrowed path.
 * @return File snapshot or a system error.
 */
[[nodiscard]] PathResult<FileStat> Stat(PathView path);

/**
 * @brief Query metadata and identity for a borrowed native file handle.
 * @param handle Open POSIX descriptor or Win32 handle.
 * @return File snapshot or a system error.
 */
[[nodiscard]] PathResult<FileStat> Stat(std::intptr_t handle);

/**
 * @brief Read the size reported by Stat().
 * @param path Borrowed path.
 * @return Byte size or a system error.
 */
[[nodiscard]] PathResult<std::uintmax_t> GetSize(PathView path);

/**
 * @brief Read the access timestamp.
 * @param path Borrowed path.
 * @return Seconds since the Unix epoch or a system error.
 */
[[nodiscard]] PathResult<double> GetATime(PathView path);

/**
 * @brief Read the modification timestamp.
 * @param path Borrowed path.
 * @return Seconds since the Unix epoch or a system error.
 */
[[nodiscard]] PathResult<double> GetMTime(PathView path);

/**
 * @brief Read the POSIX status change or Windows creation timestamp.
 * @param path Borrowed path.
 * @return Seconds since the Unix epoch or a system error.
 */
[[nodiscard]] PathResult<double> GetCTime(PathView path);

/**
 * @brief Test whether a path has an existing target.
 * @param path Borrowed path.
 * @return True if the target can be queried.
 */
[[nodiscard]] bool Exists(PathView path);

/**
 * @brief Test whether a native file handle is open.
 * @param handle POSIX descriptor or Win32 handle as returned by
 * XOS::Common::File::GetNativeHandle().
 * @return True if the handle can be queried.
 */
[[nodiscard]] bool Exists(std::intptr_t handle);

/**
 * @brief Test for an existing entry, including a dangling link.
 * @param path Borrowed path.
 * @return True if the entry can be queried without following the final link.
 */
[[nodiscard]] bool LExists(PathView path);

/**
 * @brief Test for an existing regular file through any symbolic link.
 * @param path Borrowed path.
 * @return True if the target is a regular file.
 */
[[nodiscard]] bool IsFile(PathView path);

/**
 * @brief Test for an existing directory through any symbolic link.
 * @param path Borrowed path.
 * @return True if the target is a directory.
 */
[[nodiscard]] bool IsDir(PathView path);

/**
 * @brief Test for a symbolic link, including dangling links.
 * @param path Borrowed path.
 * @return True if the entry itself is a symbolic link.
 */
[[nodiscard]] bool IsLink(PathView path);

/**
 * @brief Test for a Windows directory junction.
 * @param path Borrowed path.
 * @return True for a junction on a supporting platform.
 */
[[nodiscard]] bool IsJunction(PathView path);

/**
 * @brief Test for a filesystem mount point.
 * @param path Borrowed path.
 * @return True for a mount point detectable by the host.
 */
[[nodiscard]] bool IsMount(PathView path);

/**
 * @brief Test whether a path is on a Windows Dev Drive.
 * @param path Borrowed path.
 * @return True for a confirmed Dev Drive, false when unavailable or the query fails.
 */
[[nodiscard]] bool IsDevDrive(PathView path);

/**
 * @brief Check for reserved Windows device names or characters.
 * @param path Borrowed path.
 * @return True for a reserved component on Windows. POSIX returns false.
 */
[[nodiscard]] bool IsReserved(PathView path);

/**
 * @brief Compare the identity of two filesystem paths.
 * @param first First borrowed path.
 * @param second Second borrowed path.
 * @return True for the same file, false for different files, or a system error.
 */
[[nodiscard]] PathResult<bool> SameFile(PathView first, PathView second);

/**
 * @brief Compare two open native file handles.
 * @param first Borrowed POSIX descriptor or Win32 handle.
 * @param second Borrowed handle with the same representation.
 * @return Identity comparison or a system error.
 */
[[nodiscard]] PathResult<bool> SameOpenFile(std::intptr_t first, std::intptr_t second);

/**
 * @brief Compare two snapshots by device and file identity.
 * @param first Snapshot returned by Stat().
 * @param second Another snapshot returned by Stat().
 * @return True when both identify the same file.
 */
[[nodiscard]] bool SameStat(const FileStat& first, const FileStat& second) noexcept;

}  // namespace XOS::Common::Path

#endif  // COMMON_PATH_PATH_H
