/**
 * @file archive.h
 * @brief Opens and indexes an immutable ROF archive.
 */

#ifndef NXR_ROF_ARCHIVE_H
#define NXR_ROF_ARCHIVE_H

#include "directory-entry.h"
#include "file.h"

#include <filesystem>
#include <memory>
#include <string_view>
#include <vector>

namespace XOS::Rof {
namespace Detail {
struct ArchiveData;
}

/**
 * @brief Shared, read-only archive handle. Copies and opened files retain the mapping.
 * @details Archive files must remain unchanged for the lifetime of active handles.
 *          Archive paths use case-sensitive UTF-8 components and accept an optional leading slash.
 *          An empty path or / selects the root. Returned entry paths are archive-relative.
 */
class Archive final {
public:

    /**
     * @brief Map a ROF file and validate its directory index without reading file bodies.
     * @param path Native archive file path.
     * @return Owned archive handle or an I/O, size or format error.
     * @throws std::bad_alloc If the index cannot be allocated.
     */
    [[nodiscard]] static Result<Archive> Open(const std::filesystem::path& path);

    /**
     * @brief Query metadata using an archive-relative path.
     * @param path Archive path with an optional leading slash. Empty selects the root.
     * @return Metadata snapshot or a path error.
     */
    [[nodiscard]] Result<FileInfo> GetInfo(const std::filesystem::path& path) const;

    /**
     * @brief Open an entry for positioned reads.
     * @param path Archive path with an optional leading slash.
     * @return Open handle retaining the mapping, or a path error.
     */
    [[nodiscard]] Result<File> OpenFile(const std::filesystem::path& path) const;

    /**
     * @brief List the immediate children of a directory, ordered by UTF-8 name.
     * @param directory Archive directory with an optional leading slash. Empty selects the root.
     * @return Owned entries, including empty directories, or a path or archive error.
     */
    [[nodiscard]] Result<std::vector<DirectoryEntry>> List(
        const std::filesystem::path& directory = {}) const;

    /**
     * @brief Visit descendants recursively in UTF-8 path order, with parents before children.
     * @param directory Archive directory with an optional leading slash. Empty selects the root.
     * @param visitor Borrowed callback. Returning false stops traversal successfully.
     * @return Success or a path or archive error. The starting directory is excluded.
     * @throws Any exception raised by the callback.
     */
    [[nodiscard]] Result<void> Walk(
        const std::filesystem::path& directory,
        const EntryVisitor&          visitor) const;

private:

    friend class FileSystem;

    /**
     * @brief List direct children of a validated UTF-8 relative directory.
     * @param directory Archive-relative directory, or empty root.
     * @return Owned directory entries or a path error.
     */
    [[nodiscard]] Result<std::vector<DirectoryEntry>> ListAt(std::string_view directory) const;

    /**
     * @brief Visit an indexed directory range without materializing a result array.
     * @param directory Validated archive-relative directory, or empty root.
     * @param recursive Whether to include descendants beyond the first level.
     * @param visitor Borrowed callback that can stop enumeration.
     * @return Success or a path or archive error.
     */
    [[nodiscard]] Result<void>
    VisitAt(std::string_view directory, bool recursive, const EntryVisitor& visitor) const;

    /**
     * @brief Obtain metadata from an already converted UTF-8 path.
     * @param path Archive-relative path or empty root.
     * @return Metadata or a path error.
     */
    [[nodiscard]] Result<FileInfo> GetInfoAt(std::string_view path) const;

    /**
     * @brief Open a file from an already converted UTF-8 path.
     * @param path Archive-relative path.
     * @return Read handle or a path error.
     */
    [[nodiscard]] Result<File> OpenFileAt(std::string_view path) const;

    /**
     * @brief Adopt the validated immutable index and mapping.
     * @param data Owning archive state.
     */
    explicit Archive(std::shared_ptr<const Detail::ArchiveData> data) noexcept;

    /**
     * @brief Resolve one non-root path in the mapped directory index.
     * @param path Nonempty archive-relative path.
     * @return Borrowed entry or a path error.
     */
    [[nodiscard]] Result<const Detail::Entry*> Find(std::string_view path) const;

    /**
     * @brief Archive mapping and path index shared with open entries.
     */
    std::shared_ptr<const Detail::ArchiveData> data_;
};

}  // namespace XOS::Rof

#endif  // NXR_ROF_ARCHIVE_H
