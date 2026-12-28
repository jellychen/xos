/**
 * @file workspace.h
 * @brief Provides synchronous file and directory operations rooted at one local directory.
 */

#ifndef XOS_WORKSPACE_WORKSPACE_H
#define XOS_WORKSPACE_WORKSPACE_H

#include "batch-report.h"
#include "batch-request.h"
#include "directory-stats.h"
#include "directory-tree.h"
#include "file-info.h"
#include "search-options.h"
#include "../../common/files/file.h"
#if !defined(COMMON_PORTABLE) || defined(__EMSCRIPTEN__)
#include "../../common/files/tempfile/named-file.h"
#endif
#include "../../common/types/result.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace XOS {

namespace Detail {
struct WorkspaceRoot;
}

/**
 * @brief Binds a default-constructed workspace to a directory with SetRoot().
 * @details Each copy can be rebound independently. No operation changes the process working
 * directory. Use relative paths without parent components. A single dot denotes the root. Links can
 * be inspected and removed but never traversed. File access also rejects multiply linked files.
 * Keep the directory tree stable during each operation. Concurrent operations on a live instance
 * each use one immutable root snapshot. Rebinding affects subsequent operations. No lock is held
 * across I/O or callbacks. Coordinate conflicting changes on disk and destruction externally. Path
 * checks are separate from use and cannot secure a hostile, changing tree.
 * @code
 * XOS::Workspace space;
 * if (space.SetRoot("project") && space.WriteText("notes/today.txt", "hello")) {
 *     auto text = space.ReadText("notes/today.txt");
 * }
 * @endcode
 */
class Workspace final {
public:

    /**
     * @brief Native path type shared with Common file handles.
     */
    using Path = std::filesystem::path;

    /**
     * @brief Owned value or system error. Test the result before accessing its value.
     */
    template <class T>
    using Result = Common::Result<T, std::error_code>;

    /**
     * @brief Byte storage returned by whole-file reads.
     */
    using Bytes = std::vector<std::uint8_t>;

    /**
     * @brief Public name for WorkspaceFileInfo.
     */
    using FileInfo = WorkspaceFileInfo;

    /**
     * @brief Public name for WorkspaceDirectoryStats.
     */
    using DirectoryStats = WorkspaceDirectoryStats;

    /**
     * @brief Public name for WorkspaceDirectoryTree.
     */
    using DirectoryTree = WorkspaceDirectoryTree;

    /**
     * @brief Public name for WorkspaceSearchOptions.
     */
    using SearchOptions = WorkspaceSearchOptions;

    /**
     * @brief Public name for WorkspaceBatchRequest.
     */
    using BatchRequest = WorkspaceBatchRequest;

    /**
     * @brief Public name for WorkspaceBatchItem.
     */
    using BatchItem = WorkspaceBatchItem;

    /**
     * @brief Public name for WorkspaceBatchReport.
     */
    using BatchReport = WorkspaceBatchReport;

    /**
     * @brief Public name for WorkspaceSort.
     */
    using SortBy = WorkspaceSort;

    /**
     * @brief Public name for WorkspaceConflict.
     */
    using ConflictPolicy = WorkspaceConflict;

    /**
     * @brief Public name for WorkspaceOperation.
     */
    using Operation = WorkspaceOperation;

    /**
     * @brief Return false to cancel. The byte span expires when the callback returns.
     */
    using ChunkReader = std::function<bool(std::span<const std::uint8_t>)>;

    /**
     * @brief Return false before the next item to cancel, given completed and total counts.
     */
    using Progress = std::function<bool(std::size_t, std::size_t)>;

    /**
     * @brief Select how a whole-file write treats an existing entry.
     */
    enum class WriteMode {
        /**
         * @brief Publish a fresh file by rename after flushing its contents.
         */
        REPLACE,

        /**
         * @brief Fail if the destination exists, keeping the old contents intact.
         */
        CREATE_EXCLUSIVE,

        /**
         * @brief Append to an existing file or create it if missing.
         */
        APPEND,
    };

    /**
     * @brief One owned observation from List(), independent of the directory iterator.
     */
    struct Entry {
        /**
         * @brief Path relative to the workspace root, including the listed directory.
         */
        Path path_;

        /**
         * @brief Entry kind without following links, including Windows reparse points.
         */
        std::filesystem::file_type type_ = std::filesystem::file_type::none;
    };

    /**
     * @brief Create an unbound instance.
     */
    Workspace() noexcept = default;

    /**
     * @brief Capture one binding without copying paths or disk contents.
     * @param other Live instance that may be rebound concurrently.
     */
    Workspace(const Workspace& other) noexcept;

    /**
     * @brief Take the current binding, leaving the source unbound.
     * @param other Live instance supplying the binding.
     */
    Workspace(Workspace&& other) noexcept;

    /**
     * @brief Replace this binding with a snapshot of another instance.
     * @param other Live instance supplying the binding.
     * @return This instance after publication.
     */
    Workspace& operator=(const Workspace& other) noexcept;

    /**
     * @brief Transfer a binding between instances in two individually atomic steps.
     * @param other Source to unbind unless it is this instance.
     * @return This instance after publication.
     */
    Workspace& operator=(Workspace&& other) noexcept;

    /**
     * @brief Bind to a trusted host directory, retaining the previous binding on failure.
     * @param root Absolute or process-relative host path. Root links are resolved once.
     * @param createMissing Create missing directories when true.
     * @return Success or the validation or filesystem error.
     * @throws std::bad_alloc If path allocation fails.
     */
    [[nodiscard]] Result<void> SetRoot(const Path& root, bool createMissing = true);

    /**
     * @brief Forget the root without deleting data or closing previously returned handles.
     */
    void Reset() noexcept;

    /**
     * @brief Check the binding without accessing the filesystem.
     * @return True if a root has been set and retained.
     */
    [[nodiscard]] bool HasRoot() const noexcept;

    /**
     * @brief Check that the bound directory is still available at its original path.
     * @return Success or a lookup, type or identity error. Rebind explicitly after replacement.
     * @throws std::bad_alloc If path storage cannot be allocated.
     * @details Identity comparison requires a filesystem that reports volume and file IDs.
     */
    [[nodiscard]] Result<void> ValidateRoot() const;

    /**
     * @brief Copy the canonical root as recorded at binding time.
     * @return Owned absolute path or an empty path when unbound.
     * @throws std::bad_alloc If path storage cannot be allocated.
     */
    [[nodiscard]] Path GetRoot() const;

    /**
     * @brief Resolve a path for host APIs without creating missing entries.
     * @param path Relative name or a dot for the root.
     * @return Owned absolute path or an error for an invalid or unsafe path.
     * @throws std::bad_alloc If path allocation fails.
     */
    [[nodiscard]] Result<Path> GetAbsolutePath(const Path& path = ".") const;

    /**
     * @brief Convert a host path using the exact root spelling returned by GetRoot().
     * @param absolute Absolute name beneath the bound root, possibly missing.
     * @return Owned relative path, a dot for the root, or a validation error.
     * @throws std::bad_alloc If path allocation fails.
     */
    [[nodiscard]] Result<Path> GetRelativePath(const Path& absolute) const;

    /**
     * @brief Identify an entry without opening its target.
     * @param path Relative name to inspect.
     * @return Native kind, not_found for a missing entry, or a lookup error.
     * @throws std::bad_alloc If path allocation fails.
     */
    [[nodiscard]] Result<std::filesystem::file_type> GetType(const Path& path) const;

    /**
     * @brief Check whether an entry exists, including dangling links.
     * @param path Relative name to inspect.
     * @return Presence flag or a lookup error.
     * @throws std::bad_alloc If path allocation fails.
     */
    [[nodiscard]] Result<bool> Exists(const Path& path) const;

    /**
     * @brief Check for a regular file without following links.
     * @param path Relative name to inspect.
     * @return False for a missing entry or another kind, or an error on lookup failure.
     * @throws std::bad_alloc If path allocation fails.
     */
    [[nodiscard]] Result<bool> IsFile(const Path& path) const;

    /**
     * @brief Check for a directory without following links.
     * @param path Relative name to inspect.
     * @return False for a missing entry or another kind, or an error on lookup failure.
     * @throws std::bad_alloc If path allocation fails.
     */
    [[nodiscard]] Result<bool> IsDirectory(const Path& path) const;

    /**
     * @brief Check a regular file for zero length or a directory for no children.
     * @param path Relative name to inspect.
     * @return Emptiness flag or a validation or filesystem error.
     * @throws std::bad_alloc If path allocation fails.
     */
    [[nodiscard]] Result<bool> IsEmpty(const Path& path) const;

    /**
     * @brief Query the logical length of a regular file.
     * @param path Relative file name.
     * @return Length in bytes or a validation or filesystem error.
     * @throws std::bad_alloc If path allocation fails.
     */
    [[nodiscard]] Result<std::uintmax_t> GetFileSize(const Path& path) const;

    /**
     * @brief Query a file or directory modification timestamp.
     * @param path Relative name to inspect.
     * @return Native filesystem clock time or a validation or filesystem error.
     * @throws std::bad_alloc If path allocation fails.
     */
    [[nodiscard]] Result<std::filesystem::file_time_type> GetLastWriteTime(const Path& path) const;

    /**
     * @brief Query storage on the filesystem containing the root.
     * @return Capacity, free and available bytes as reported by the host, or an error.
     * @throws std::bad_alloc If path allocation fails.
     */
    [[nodiscard]] Result<std::filesystem::space_info> GetSpace() const;

    /**
     * @brief Open a file for streaming, positioned I/O, locking or metadata access.
     * @param path Relative file name. Creating dispositions also create missing parents.
     * @param options Common access and disposition. Final link refusal is always enabled.
     * @return Independent owner valid across Reset() until closed or destroyed, or an error.
     * @throws std::bad_alloc If path allocation fails.
     */
    [[nodiscard]] Result<Common::File> OpenFile(
        const Path&             path,
        Common::FileOpenOptions options = {}) const;

    /**
     * @brief Read an entire regular file, preserving every byte.
     * @param path Relative file name.
     * @param maxBytes Inclusive byte limit. Zero permits only an empty file.
     * @return Owned bytes, file_too_large above the limit, or another filesystem error.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<Bytes> ReadFile(
        const Path& path,
        std::size_t maxBytes = (std::numeric_limits<std::size_t>::max)()) const;

    /**
     * @brief Read text without encoding or newline conversion.
     * @param path Relative file name.
     * @param maxBytes Inclusive byte limit, including embedded zeros.
     * @return Owned string or the corresponding ReadFile() error.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<std::string> ReadText(
        const Path& path,
        std::size_t maxBytes = (std::numeric_limits<std::size_t>::max)()) const;

    /**
     * @brief Write a regular file and create missing parents.
     * @param path Relative file name.
     * @param bytes Bytes borrowed until return.
     * @param mode Replacement uses fresh metadata. Other modes may leave partial writes.
     * @return Success or the first validation, creation, transfer or publication error.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<void> WriteFile(
        const Path&                   path,
        std::span<const std::uint8_t> bytes,
        WriteMode                     mode = WriteMode::REPLACE) const;

    /**
     * @brief Write text verbatim, including embedded zeros.
     * @param path Relative file name.
     * @param text Text borrowed until return.
     * @param mode Same publication and partial-write semantics as WriteFile().
     * @return Success or the corresponding WriteFile() error.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<void>
    WriteText(const Path& path, std::string_view text, WriteMode mode = WriteMode::REPLACE) const;

    /**
     * @brief Truncate or extend an existing regular file.
     * @param path Relative file name.
     * @param size Nonnegative new length in bytes.
     * @return Success or a validation, open, resize or close error.
     * @throws std::bad_alloc If path allocation fails.
     */
    [[nodiscard]] Result<void> ResizeFile(const Path& path, std::int64_t size) const;

    /**
     * @brief Ensure a directory and all its parents exist.
     * @param path Relative directory name.
     * @return Success including existing directories, or a validation or creation error.
     * @throws std::bad_alloc If path allocation fails.
     */
    [[nodiscard]] Result<void> CreateDirectories(const Path& path) const;

    /**
     * @brief Rename an existing directory within its parent without replacing another entry.
     * @param path Relative directory path below the workspace root.
     * @param newName Single new name without a parent path or trailing separator.
     * @return Success or a validation or rename error. Use Move() to change parents.
     * @throws std::bad_alloc If path allocation fails.
     */
    [[nodiscard]] Result<void> RenameDirectory(const Path& path, const Path& newName) const;

    /**
     * @brief Delete a directory below the root, refusing files and links as the target.
     * @param path Relative directory path.
     * @param recursive Delete descendants first when true. Otherwise require an empty directory.
     * @return Removed entry count including the directory, zero if absent, or an error.
     * @details A nonrecursive failure leaves children intact. Recursive deletion can be partial.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<std::uintmax_t> DeleteDirectory(const Path& path, bool recursive = false)
        const;

    /**
     * @brief List entries in native path order, excluding the starting directory.
     * @param path Relative directory name or a dot for the root.
     * @param recursive Include descendants without traversing links.
     * @return Owned entries or the first error without a partial list.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<std::vector<Entry>> List(const Path& path = ".", bool recursive = false)
        const;

    /**
     * @brief Copy one regular file to a new name, creating missing parent directories.
     * @param source Existing relative file name.
     * @param destination New relative file name.
     * @return Success or a filesystem error. An interrupted copy may leave partial data.
     * @throws std::bad_alloc If path allocation fails.
     */
    [[nodiscard]] Result<void> CopyFileTo(const Path& source, const Path& destination) const;

    /**
     * @brief Rename a file or directory without replacing an existing entry.
     * @param source Existing relative name below the root.
     * @param destination New relative name in an existing directory on the same filesystem.
     * @return Success or a validation or rename error.
     * @throws std::bad_alloc If path allocation fails.
     */
    [[nodiscard]] Result<void> Move(const Path& source, const Path& destination) const;

    /**
     * @brief Unlink a single file, link or empty directory. The root is protected.
     * @param path Relative entry name.
     * @return True if removed, false if absent, or a validation or removal error.
     * @throws std::bad_alloc If path allocation fails.
     */
    [[nodiscard]] Result<bool> Remove(const Path& path) const;

    /**
     * @brief Remove one entry and all descendants without following links or deleting the root.
     * @param path Relative entry name below the root.
     * @return Removed entry count, zero if absent, or an error after possible partial removal.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<std::uintmax_t> RemoveAll(const Path& path) const;

    /**
     * @brief Construct an independent workspace with a checked root.
     * @param root Trusted host directory.
     * @param createMissing Create missing parents when true.
     * @return Bound workspace or a binding error.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] static Result<Workspace> Open(const Path& root, bool createMissing = true);

    /**
     * @brief Bind an independent workspace to a checked descendant.
     * @param path Relative workspace name.
     * @param createMissing Create missing directories when true.
     * @return New workspace unaffected by later parent rebinding, or an error.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<Workspace> OpenSubdirectory(const Path& path, bool createMissing = false)
        const;

    /**
     * @brief Validate and normalize a workspace name.
     * @param path Relative workspace name.
     * @return Relative spelling without redundant dots or separators, or a path error.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<Path> NormalizePath(const Path& path) const;

    /**
     * @brief Combine two checked relative names.
     * @param parent Relative parent path.
     * @param child Relative suffix.
     * @return Normalized relative path or an error.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<Path> JoinPath(const Path& parent, const Path& child) const;

    /**
     * @brief Get the final component of a checked name.
     * @param path Relative workspace name.
     * @return Owned path component, empty for the root, or an error.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<Path> GetFileName(const Path& path) const;

    /**
     * @brief Get the stem without the final extension of a checked name.
     * @param path Relative workspace name.
     * @return Owned path component, empty for the root, or an error.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<Path> GetFileStem(const Path& path) const;

    /**
     * @brief Get the extension including the dot of a checked name.
     * @param path Relative workspace name.
     * @return Owned path component, empty for the root, or an error.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<Path> GetExtension(const Path& path) const;

    /**
     * @brief Get the relative parent directory of a checked name.
     * @param path Relative workspace name.
     * @return A dot for top-level children, otherwise the parent, empty for the root, or an error.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<Path> GetParentPath(const Path& path) const;

    /**
     * @brief Compute a new filename without changing the filesystem.
     * @param path Relative workspace name.
     * @param extension New extension with or without a dot, empty to strip.
     * @return Checked relative name or an error.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<Path> ReplaceExtension(const Path& path, const Path& extension) const;

    /**
     * @brief Count components below the root.
     * @param path Relative workspace name.
     * @return Zero for the root, one for a direct child, or a path error.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<std::size_t> GetPathDepth(const Path& path) const;

    /**
     * @brief Check strict ancestry using native path components.
     * @param parent Candidate parent.
     * @param child Candidate descendant.
     * @return True for a descendant, false for equality or siblings, or a lookup error.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<bool> IsSubpath(const Path& parent, const Path& child) const;

    /**
     * @brief Check native identity of two existing safe names.
     * @param source Source relative to the workspace.
     * @param destination Target relative to the workspace.
     * @return True if the names identify the same entry, or a lookup error.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<bool> IsSameFile(const Path& source, const Path& destination) const;

    /**
     * @brief Suggest an unused sibling with a numbered suffix if needed.
     * @param path Relative workspace name.
     * @return Normalized suggestion or an error. This call does not reserve the name.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<Path> GenerateUniquePath(const Path& path) const;

    /**
     * @brief Check whether a relative workspace path passes all resolution checks.
     * @param path Relative workspace name.
     * @return True for an accepted name, including a missing leaf. False on any lookup failure.
     * @throws std::bad_alloc If path allocation fails.
     */
    [[nodiscard]] bool IsValidPath(const Path& path) const;

    /**
     * @brief Check whether an absolute host path passes all resolution checks.
     * @param absolute Absolute host name.
     * @return True for an accepted name, including a missing leaf. False on any lookup failure.
     * @throws std::bad_alloc If path allocation fails.
     */
    [[nodiscard]] bool IsInsideWorkspace(const Path& absolute) const;

    /**
     * @brief Read names, size, permissions and timestamps for a regular file or directory.
     * @param path Relative workspace name.
     * @return Owned metadata with optional host fields, or a lookup error.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<FileInfo> GetFileInfo(const Path& path) const;

    /**
     * @brief Read metadata for a directory only.
     * @param path Relative directory, or a dot for the root.
     * @return Directory metadata or a lookup or type error.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<FileInfo> GetDirectoryInfo(const Path& path = ".") const;

    /**
     * @brief Set permissions on a checked file or directory.
     * @param path Relative workspace name.
     * @param permissions Replacement permission bits supported by the host.
     * @return Success or a validation or host error.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<void> SetPermissions(const Path& path, std::filesystem::perms permissions)
        const;

    /**
     * @brief Create exactly one directory with an existing parent.
     * @param path Relative workspace name.
     * @return Success for a new directory or an error including file_exists.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<void> CreateSingleDirectory(const Path& path) const;

    /**
     * @brief Check a directory for children.
     * @param path Relative directory, or a dot for the root.
     * @return True for an empty directory or a lookup or type error.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<bool> IsDirectoryEmpty(const Path& path = ".") const;

    /**
     * @brief Check for any child including a link or hidden entry.
     * @param path Relative directory, or a dot for the root.
     * @return True for a nonempty directory or a lookup error.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<bool> HasChildren(const Path& path = ".") const;

    /**
     * @brief Count immediate children of all kinds.
     * @param path Relative directory, or a dot for the root.
     * @return Number of directory entries or a listing error.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<std::size_t> GetChildCount(const Path& path = ".") const;

    /**
     * @brief List only regular files in path order.
     * @param path Relative directory, or a dot for the root.
     * @param recursive Include descendants when true.
     * @return Owned entries or the first listing error.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<std::vector<Entry>> ListFiles(
        const Path& path      = ".",
        bool        recursive = false) const;

    /**
     * @brief List only ordinary directories in path order.
     * @param path Relative directory, or a dot for the root.
     * @param recursive Include descendants when true.
     * @return Owned entries or the first listing error.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<std::vector<Entry>> ListDirectories(
        const Path& path      = ".",
        bool        recursive = false) const;

    /**
     * @brief Summarize a directory excluding the starting node.
     * @param path Relative directory, or a dot for the root.
     * @param recursive Include descendants when true.
     * @return Owned totals or a lookup or size overflow error.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<DirectoryStats> GetDirectoryStats(
        const Path& path      = ".",
        bool        recursive = true) const;

    /**
     * @brief Sum the logical lengths of regular files.
     * @param path Relative directory, or a dot for the root.
     * @param recursive Include descendants when true.
     * @return Total bytes or a traversal error.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<std::uintmax_t> GetDirectorySize(
        const Path& path      = ".",
        bool        recursive = true) const;

    /**
     * @brief Build a nested tree without traversing links.
     * @param path Relative directory, or a dot for the root.
     * @return Owned root node and descendants or a listing error.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<DirectoryTree> GetDirectoryTree(const Path& path = ".") const;

    /**
     * @brief Delete the children of a named subdirectory but preserve the directory.
     * @param path Relative workspace name.
     * @return Removed entry count or the first error after possible partial removal.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<std::uintmax_t> ClearDirectory(const Path& path) const;

    /**
     * @brief Prune empty directories below the named parent in postorder.
     * @param path Relative directory, or a dot for the root.
     * @return Removed directory count or the first error.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<std::uintmax_t> RemoveEmptyDirectories(const Path& path = ".") const;

    /**
     * @brief Search regular files and directories with optional filtering and sorting.
     * @param path Relative directory, or a dot for the root.
     * @param options Borrowed traversal and filtering rules.
     * @return Owned page of matches or a validation or traversal error.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<std::vector<FileInfo>> Search(
        const Path&          path    = ".",
        const SearchOptions& options = {}) const;

    /**
     * @brief Find the first match in sorted order.
     * @param path Relative workspace name.
     * @param options Borrowed selection rules. The page offset is honored.
     * @return Owned match, nullopt for none, or a search error.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<std::optional<FileInfo>> FindFirst(
        const Path&          path,
        const SearchOptions& options = {}) const;

    /**
     * @brief Create an empty file exclusively, including missing parents.
     * @param path Relative regular file name.
     * @return Success or a creation error, including an occupied name.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<void> CreateEmptyFile(const Path& path) const;

    /**
     * @brief Rename a regular file within its parent.
     * @param path Relative regular file name.
     * @param newName Single unoccupied name in the current parent.
     * @return Success or a path, type or rename error.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<void> RenameFile(const Path& path, const Path& newName) const;

    /**
     * @brief Delete a regular file without accepting directories or links.
     * @param path Relative regular file name.
     * @return True if removed, false if absent, or a type or deletion error.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<bool> DeleteRegularFile(const Path& path) const;

    /**
     * @brief Truncate an existing regular file to zero bytes.
     * @param path Relative regular file name.
     * @return Success or a resize error.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<void> ClearFile(const Path& path) const;

    /**
     * @brief Append text verbatim, creating the file if missing.
     * @param path Relative regular file name.
     * @param text Text borrowed for this call.
     * @return Success or a write error after possible partial progress.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<void> AppendText(const Path& path, std::string_view text) const;

    /**
     * @brief Append bytes, creating the file if missing.
     * @param path Relative regular file name.
     * @param bytes Bytes borrowed for this call.
     * @return Success or a write error after possible partial progress.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<void> AppendFile(const Path& path, std::span<const std::uint8_t> bytes)
        const;

    /**
     * @brief Create a missing file or update its modification time without truncation.
     * @param path Relative regular file name.
     * @return Success or a validation or filesystem error.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<void> Touch(const Path& path) const;

    /**
     * @brief Read a bounded file range without loading the entire file.
     * @param path Relative regular file name.
     * @param offset Nonnegative byte offset.
     * @param length Maximum number of bytes.
     * @return Bytes through the requested end or EOF, or a transfer error.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<Bytes> ReadRange(const Path& path, std::int64_t offset, std::size_t length)
        const;

    /**
     * @brief Update or extend an existing file without truncating its remaining contents.
     * @param path Relative regular file name.
     * @param offset Nonnegative byte offset.
     * @param bytes Bytes borrowed for this call.
     * @return Success or a transfer error after possible partial progress.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<void>
    WriteRange(const Path& path, std::int64_t offset, std::span<const std::uint8_t> bytes) const;

    /**
     * @brief Stream a file using a single reusable buffer.
     * @param path Relative regular file name.
     * @param reader Synchronous callback. Return false to stop reading.
     * @param chunkSize Positive buffer capacity in bytes.
     * @return Success at EOF, operation_canceled on request, or an I/O error.
     * @throws std::bad_alloc On buffer allocation failure. Callback exceptions propagate.
     */
    [[nodiscard]] Result<void> ReadChunks(
        const Path&        path,
        const ChunkReader& reader,
        std::size_t        chunkSize = 64 * 1024) const;

    /**
     * @brief Read all LF or CRLF lines, retaining empty lines without their terminators.
     * @param path Relative regular file name.
     * @return Owned lines or a read error.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<std::vector<std::string>> ReadLines(const Path& path) const;

    /**
     * @brief Read a prefix of lines, stopping once enough have been collected.
     * @param path Relative regular file name.
     * @param count Maximum number of lines to return.
     * @return Owned lines or the first transfer error.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<std::vector<std::string>> ReadFirstLines(
        const Path& path,
        std::size_t count) const;

    /**
     * @brief Read the last lines, scanning backwards in blocks when the file reports a length.
     * @param path Relative regular file name.
     * @param count Maximum number of lines to return.
     * @return Owned lines or the first transfer error.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<std::vector<std::string>> ReadLastLines(
        const Path& path,
        std::size_t count) const;

    /**
     * @brief Write a sequence of lines with a final LF per line.
     * @param path Relative regular file name.
     * @param lines Strings borrowed until return, each followed by LF.
     * @param mode Publication policy.
     * @return Success or a size or publication error.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<void> WriteLines(
        const Path&                  path,
        std::span<const std::string> lines,
        WriteMode                    mode = WriteMode::REPLACE) const;

    /**
     * @brief Compare exact file contents with bounded memory.
     * @param source Source relative to the workspace.
     * @param destination Target relative to the workspace.
     * @return True for byte equality or an open or transfer error.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<bool> CompareFiles(const Path& source, const Path& destination) const;

    /**
     * @brief Calculate a streaming CRC32C checksum for accidental corruption detection.
     * @param path Relative regular file name.
     * @return Unsigned CRC32C or a read error.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<std::uint32_t> CalculateChecksum(const Path& path) const;

    /**
     * @brief Compare the current file checksum with a stored value.
     * @param path Relative regular file name.
     * @param expected Expected CRC32C value.
     * @return True for a match, false for a mismatch, or a read error.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<bool> VerifyChecksum(const Path& path, std::uint32_t expected) const;

#if !defined(COMMON_PORTABLE) || defined(__EMSCRIPTEN__)
    /**
     * @brief Create a private temporary directory inside an existing workspace directory.
     * @param path Relative directory, or a dot for the root.
     * @return Move-only owner that attempts cleanup on destruction, or a creation error.
     * @throws std::bad_alloc If storage allocation fails.
     * @details Keep the parent tree stable until cleanup. Resetting the workspace leaves the owner
     * live.
     */
    [[nodiscard]] Result<Common::TemporaryDirectory> CreateTemporaryDirectory(
        const Path& path = ".") const;

    /**
     * @brief Create a private temporary file inside an existing workspace directory.
     * @param path Relative directory, or a dot for the root.
     * @return Move-only owner that attempts cleanup on destruction, or a creation error.
     * @throws std::bad_alloc If storage allocation fails.
     * @details Keep the parent tree stable until cleanup. Resetting the workspace leaves the owner
     * live.
     */
    [[nodiscard]] Result<Common::TempFile::NamedFile> CreateTemporaryFile(
        const Path& path = ".") const;
#endif

    /**
     * @brief Copy a disjoint directory tree without following links.
     * @param source Source relative to the workspace.
     * @param destination Target relative to the workspace.
     * @param policy Collision policy for the destination.
     * @return Actual relative target, empty on an intentional skip, or a transfer error.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<Path> CopyDirectory(
        const Path&    source,
        const Path&    destination,
        ConflictPolicy policy = ConflictPolicy::FAIL) const;

    /**
     * @brief Move a directory into an existing parent.
     * @param source Source relative to the workspace.
     * @param destination Target relative to the workspace.
     * @param policy Collision policy for the destination.
     * @return Actual relative target, empty on an intentional skip, or a transfer error.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<Path> MoveDirectory(
        const Path&    source,
        const Path&    destination,
        ConflictPolicy policy = ConflictPolicy::FAIL) const;

    /**
     * @brief Copy a regular file with an explicit collision policy.
     * @param source Source relative to the workspace.
     * @param destination Target relative to the workspace.
     * @param policy Collision policy for the destination.
     * @return Actual relative target, empty on an intentional skip, or a transfer error.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<Path>
    CopyFileTo(const Path& source, const Path& destination, ConflictPolicy policy) const;

    /**
     * @brief Rename or move an entry with an explicit collision policy.
     * @param source Source relative to the workspace.
     * @param destination Target relative to the workspace.
     * @param policy Collision policy for the destination.
     * @return Actual relative target, empty on an intentional skip, or a transfer error.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<Path>
    Move(const Path& source, const Path& destination, ConflictPolicy policy) const;

    /**
     * @brief Apply an ordered batch with item-level progress and cancellation.
     * @param requests Ordered requests borrowed through this call.
     * @param progress Optional callback before each item. Return false to stop.
     * @param stopOnError Stop at the first failed item when true.
     * @return Report with per-item errors, or a root error before processing begins.
     * @throws std::bad_alloc On allocation failure. Callback exceptions propagate.
     * @details Use one binding for all items. Keep the requests stable during
     *          callbacks.
     */
    [[nodiscard]] Result<BatchReport> RunBatch(
        std::span<const BatchRequest> requests,
        const Progress&               progress    = {},
        bool                          stopOnError = true) const;

    /**
     * @brief Search by final name or filename glob.
     * @param path Relative directory, or a dot for the root.
     * @param pattern Filename glob applied to files and directories.
     * @param recursive Include descendants when true.
     * @return Owned matching entries or a traversal error.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<std::vector<FileInfo>>
    FindByName(const Path& path, const Path& pattern, bool recursive = false) const;

    /**
     * @brief Select regular files by literal extension.
     * @param path Relative directory, or a dot for the root.
     * @param extension One file extension including its leading dot.
     * @param recursive Include descendants when true.
     * @return Owned matching files or a traversal error.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<std::vector<FileInfo>>
    FindByExtension(const Path& path, const Path& extension, bool recursive = false) const;

    /**
     * @brief Search ordinary file contents for a literal, including across chunk boundaries.
     * @param path Relative directory, or a dot for the root.
     * @param text Nonempty literal byte sequence, borrowed through the call.
     * @param recursive Include descendants when true.
     * @return Owned matching files or the first traversal or read error.
     * @throws std::bad_alloc If storage allocation fails.
     */
    [[nodiscard]] Result<std::vector<FileInfo>>
    SearchText(const Path& path, std::string_view text, bool recursive = false) const;

private:

    /**
     * @brief Publish path and identity together. A null pointer denotes an unbound instance.
     * @details Use the shared pointer atomic functions on libraries without the specialization.
     *          Capture a local Workspace copy before any operation that needs multiple lookups.
     */
#if defined(__cpp_lib_atomic_shared_ptr)
    std::atomic<std::shared_ptr<const Detail::WorkspaceRoot>> binding_;
#else
    std::shared_ptr<const Detail::WorkspaceRoot> binding_;
#endif
};

}

#endif
