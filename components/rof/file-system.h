/**
 * @file file-system.h
 * @brief Process-wide, read-only archive and directory mount registry.
 */

#ifndef NXR_ROF_FILE_SYSTEM_H
#define NXR_ROF_FILE_SYSTEM_H

#include "archive.h"

#include <map>

namespace XOS::Rof {
namespace Detail {
struct Mount;

/**
 * @brief Ordered mount registry and snapshot representation.
 */
using MountTable = std::map<std::string, std::shared_ptr<const Mount>, std::less<>>;
}  // namespace Detail

/**
 * @brief Thread-safe virtual file system accessed through Instance().
 * @details Virtual paths use forward slashes and case-sensitive mount names. Paths with and
 *          without a leading slash are resolved from the virtual root. The longest matching
 *          mount point owns each lookup. Already open files survive Unmount().
 */
class FileSystem final {
public:

    /**
     * @brief Access the process-wide mount registry.
     * @return Reference valid until process shutdown.
     */
    [[nodiscard]] static FileSystem& Instance();

    /**
     * @brief Open and mount a ROF archive.
     * @param mountPath Virtual mount point. Use / for the root.
     * @param archivePath Native path to an archive that stays immutable while in use.
     * @return Success, a path or archive error, or file_exists for a duplicate mount point.
     */
    [[nodiscard]] Result<void> MountArchive(
        const std::filesystem::path& mountPath,
        const std::filesystem::path& archivePath);

    /**
     * @brief Register an existing native directory at a virtual mount point.
     * @param mountPath Virtual mount point with an optional leading slash.
     * @param directory Native directory. Do not concurrently replace or redirect its ancestry.
     * @return Success, a filesystem error, or file_exists for a duplicate mount point.
     * @details Local directory trees must be trusted. Links resolving outside the root fail.
     */
    [[nodiscard]] Result<void> MountDirectory(
        const std::filesystem::path& mountPath,
        const std::filesystem::path& directory);

    /**
     * @brief Remove the mount at exactly the given virtual path.
     * @param mountPath Virtual mount point with an optional leading slash.
     * @return Success or a path error.
     */
    [[nodiscard]] Result<void> Unmount(const std::filesystem::path& mountPath);

    /**
     * @brief Query file or directory attributes through the active mount.
     * @param path Virtual path with an optional leading slash.
     * @return Owning metadata snapshot or a path, filesystem or archive error.
     */
    [[nodiscard]] Result<FileInfo> GetInfo(const std::filesystem::path& path) const;

    /**
     * @brief Open a regular file through the active mount.
     * @param path Virtual path with an optional leading slash.
     * @return Independent read handle or a path, filesystem or archive error.
     */
    [[nodiscard]] Result<File> OpenFile(const std::filesystem::path& path) const;

    /**
     * @brief Read a range through the active mount.
     * @param path Virtual file path with an optional leading slash.
     * @param offset First logical byte to read.
     * @param output Borrowed writable destination.
     * @return Bytes read, zero at EOF, or an error.
     */
    [[nodiscard]] Result<std::size_t> ReadAt(
        const std::filesystem::path& path,
        std::uint64_t                offset,
        std::span<std::uint8_t>      output) const;

    /**
     * @brief Read an entire file through the active mount.
     * @param path Virtual file path with an optional leading slash.
     * @param maxBytes Maximum logical size to allocate in bytes.
     * @return Owned bytes or a path, size, filesystem or archive error.
     */
    [[nodiscard]] Result<std::vector<std::uint8_t>> ReadFile(
        const std::filesystem::path& path,
        std::size_t                  maxBytes) const;

    /**
     * @brief List immediate children in UTF-8 basename order, including nested mount points.
     * @param directory Virtual directory with an optional leading slash. Omit it for the root.
     * @return Owned directory entries or a path, filesystem or archive error.
     */
    [[nodiscard]] Result<std::vector<DirectoryEntry>> List(
        const std::filesystem::path& directory = "/") const;

    /**
     * @brief Walk a virtual subtree in depth-first order, with siblings sorted by UTF-8 name.
     * @param directory Virtual starting directory, excluded from the visit.
     * @param visitor Borrowed callback. Return false to stop without an error.
     * @return Success or a path, filesystem or archive error.
     * @throws Any exception raised by the callback.
     * @details The traversal captures one mount snapshot. Local directory contents are live.
     */
    [[nodiscard]] Result<void> Walk(
        const std::filesystem::path& directory,
        const EntryVisitor&          visitor) const;

private:

    /**
     * @brief Initialize the empty process-wide registry.
     */
    FileSystem() = default;

    /**
     * @brief Keep the process-wide registry unique.
     * @param other Registry that cannot be copied.
     */
    FileSystem(const FileSystem& other) = delete;

    /**
     * @brief Prevent replacement of the process-wide registry.
     * @param other Registry that cannot be assigned.
     * @return No value because assignment is disabled.
     */
    FileSystem& operator=(const FileSystem& other) = delete;

    /**
     * @brief Register a prepared backing store at an unused absolute virtual path.
     * @param mountPath Validated UTF-8 mount point.
     * @param mount Owning handle to the prepared backing store.
     * @return Success or file_exists.
     */
    [[nodiscard]] Result<void> Insert(
        std::string_view                     mountPath,
        std::shared_ptr<const Detail::Mount> mount);

    /**
     * @brief Locate the longest matching mount in the registry or a captured snapshot.
     * @param mounts Borrowed mount registry protected by the caller when necessary.
     * @param path Validated UTF-8 absolute virtual path.
     * @param relative Updated to a borrowed suffix within the caller's path storage.
     * @return Shared mount, or nullptr if no mount owns the path.
     */
    [[nodiscard]] static std::shared_ptr<const Detail::Mount>
    Find(const Detail::MountTable& mounts, std::string_view path, std::string_view& relative);

    /**
     * @brief Copy the mount registry while holding its shared lock.
     * @return Snapshot retaining the mounted backings across unmounts.
     */
    [[nodiscard]] Detail::MountTable Snapshot() const;

    /**
     * @brief List one virtual directory using a single mount snapshot.
     * @param mounts Immutable mount snapshot.
     * @param path Validated absolute virtual directory.
     * @return Owned child entries or a path, filesystem or archive error.
     */
    [[nodiscard]] static Result<std::vector<DirectoryEntry>> ListAt(
        const Detail::MountTable& mounts,
        std::string_view          path);

    /**
     * @brief Ordered registry with allocation-free prefix lookup from string views.
     */
    Detail::MountTable mounts_;
};

}  // namespace XOS::Rof

#endif  // NXR_ROF_FILE_SYSTEM_H
