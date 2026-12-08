/**
 * @file file-snapshot.cc
 * @brief Reads filesystem snapshots without following directory symlinks.
 */

#include "file-snapshot.h"
#include "../backend-internal.h"

#include <algorithm>
#include <type_traits>

namespace XOS::Platform::Internal {
namespace {

namespace fs = std::filesystem;

/**
 * @brief Recognizes a disappearing entry or a parent replaced with a file.
 * @param error Error returned by a filesystem query.
 * @return True when the requested path no longer resolves.
 */
bool Missing(const std::error_code& error) {
    return error == std::errc::no_such_file_or_directory || error == std::errc::not_a_directory;
}

/**
 * @brief Reads an entry without interpreting a normal race with removal as a scan failure.
 * @param path Absolute path under observation.
 * @return Entry metadata, an empty optional for a missing path, or a filesystem error.
 */
Result<std::optional<FileEntry>> ReadEntry(const fs::path& path) {
    std::error_code error;
    auto            entry = ReadFileMetadata(path, error);
    if (!error && entry && entry->type_ == fs::file_type::symlink) {
        entry->link_ = fs::read_symlink(path, error);
        if (error == std::errc::invalid_argument) {
            // A writer replaced the symlink during the query. Keep the previous scan for retry.
            return Unavailable("A symbolic link changed during the filesystem scan");
        }
    }
    if (Missing(error)) {
        return std::nullopt;
    }
    if (error) {
        return FileError(error);
    }
    return entry;
}

/**
 * @brief Adds all entries from a directory iterator or rejects the incomplete snapshot.
 * @tparam Iterator Flat or recursive filesystem directory iterator.
 * @param current Iterator positioned at the first accessible entry.
 * @param snapshot Snapshot being populated.
 * @param maxEntries Maximum entries to retain including the root, or zero for unlimited.
 * @param stop Cancellation checked before reading each entry.
 * @return Success after traversal or the first filesystem error encountered.
 */
template <class Iterator>
ActionResult ReadChildren(
    Iterator        current,
    FileSnapshot&   snapshot,
    std::size_t     maxEntries,
    std::stop_token stop) {
    for (Iterator end; current != end;) {
        if (stop.stop_requested()) {
            return Error{ErrorCode::CANCELLED, "The filesystem scan was cancelled"};
        }
        const auto& path  = current->path();
        auto        entry = ReadEntry(path);
        if (auto* error = std::get_if<Error>(&entry)) {
            return std::move(*error);
        }
        auto& item = std::get<std::optional<FileEntry>>(entry);
        if constexpr (std::is_same_v<Iterator, fs::recursive_directory_iterator>) {
            if (!item || item->type_ != fs::file_type::directory) {
                // The iterator may have cached the type before a path was replaced by a symlink.
                current.disable_recursion_pending();
            }
        }
        if (item) {
            if (maxEntries != 0 && snapshot.size() >= maxEntries) {
                return Error{
                    ErrorCode::RESOURCE_EXHAUSTED,
                    "The file watch snapshot entry limit was exceeded"};
            }
            snapshot.emplace_back(path, std::move(*item));
        }

        // A traversal error can hide an entire subtree. Keep the previous scan in that case.
        std::error_code error;
        current.increment(error);
        if (error) {
            return FileError(error);
        }
    }
    return std::monostate{};
}

}  // namespace

/**
 * @brief Detects differences while allowing for providers with optional native fields.
 * @param other Entry for the same path from another scan.
 * @return True if any comparable field changed.
 */
bool FileEntry::ChangedFrom(const FileEntry& other) const {
    return type_ != other.type_ || permissions_ != other.permissions_ ||
           modified_ != other.modified_ || size_ != other.size_ || link_ != other.link_ ||
           WasReplaced(other) || (changed_ && other.changed_ && changed_ != other.changed_);
}

/**
 * @brief Checks whether two native identifiers refer to different filesystem objects.
 * @param other Entry recorded at the same path by another scan.
 * @return True when both entries have usable identities and they differ.
 */
bool FileEntry::WasReplaced(const FileEntry& other) const {
    return identity_ && other.identity_ && identity_ != other.identity_;
}

/**
 * @brief Captures a complete flat or recursive snapshot of one absolute path.
 * @param root File or directory path to inspect.
 * @param recursive Whether to inspect nested directories below the root.
 * @param snapshot Reusable output, valid when the scan succeeds.
 * @param maxEntries Maximum entries to retain including the root, or zero for unlimited.
 * @param stop Cancellation checked between filesystem operations.
 * @return Success or a portable error for a partial read.
 */
ActionResult ReadFileSnapshot(
    const fs::path& root,
    bool            recursive,
    FileSnapshot&   snapshot,
    std::size_t     maxEntries,
    std::stop_token stop) {
    if (stop.stop_requested()) {
        return Error{ErrorCode::CANCELLED, "The filesystem scan was cancelled"};
    }
    snapshot.clear();
    auto entry = ReadEntry(root);
    if (auto* error = std::get_if<Error>(&entry)) {
        return std::move(*error);
    }
    auto& item = std::get<std::optional<FileEntry>>(entry);
    if (!item) {
        return std::monostate{};
    }

    const bool directory = item->type_ == fs::file_type::directory;
    snapshot.emplace_back(root, std::move(*item));
    if (!directory) {
        return std::monostate{};
    }

    std::error_code error;
    ActionResult    result;
    if (recursive) {
        fs::recursive_directory_iterator children(root, error);
        if (!error) {
            result = ReadChildren(std::move(children), snapshot, maxEntries, stop);
        }
    } else {
        fs::directory_iterator children(root, error);
        if (!error) {
            result = ReadChildren(std::move(children), snapshot, maxEntries, stop);
        }
    }
    if (error) {
        return FileError(error);
    }
    if (auto* failure = std::get_if<Error>(&result)) {
        return std::move(*failure);
    }

    if (stop.stop_requested()) {
        return Error{ErrorCode::CANCELLED, "The filesystem scan was cancelled"};
    }
    // Sort once after collecting the directory entries. The root remains first for scope checks.
    const auto children = snapshot.begin() + 1;
    std::sort(children, snapshot.end(), [](const auto& left, const auto& right) {
        return left.first < right.first;
    });
    if (std::adjacent_find(children, snapshot.end(), [](const auto& left, const auto& right) {
            return left.first == right.first;
        }) != snapshot.end()) {
        return Unavailable("A directory entry was repeated during the filesystem scan");
    }

    // Reject a traversal that may have crossed between two objects at the same root path.
    if (stop.stop_requested()) {
        return Error{ErrorCode::CANCELLED, "The filesystem scan was cancelled"};
    }
    auto latest = ReadFileMetadata(root, error);
    if (error && !Missing(error)) {
        return FileError(error);
    }
    if (!latest || latest->type_ != fs::file_type::directory ||
        latest->WasReplaced(snapshot.front().second)) {
        return Unavailable("The watched directory changed during the filesystem scan");
    }
    return std::monostate{};
}

}  // namespace XOS::Platform::Internal
