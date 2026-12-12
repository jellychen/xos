/**
 * @file unsupported.cc
 * @brief Preserves the public ROF API on targets without the native archive dependencies.
 */

#include "rof.h"

namespace XOS::Rof {
namespace {

/**
 * @brief Report a missing backend before inspecting paths, buffers or callbacks.
 * @tparam T Payload type of the requested operation.
 * @return Portable unsupported-operation status.
 */
template <class T>
Result<T> Unsupported() {
    return Result<T>::Failure(std::make_error_code(std::errc::operation_not_supported));
}

}  // namespace

/**
 * @brief Reject packing without creating a staging file.
 * @param source Unused input directory.
 * @param destination Unused output path.
 * @param compression Unused storage mode.
 * @return Unsupported operation.
 */
Result<void> PackDirectory(
    const std::filesystem::path& /*source*/,
    const std::filesystem::path& /*destination*/,
    Compression /*compression*/) {
    return Unsupported<void>();
}

/**
 * @brief Reject extraction without creating a directory.
 * @param archive Unused archive path.
 * @param destination Unused output directory.
 * @return Unsupported operation.
 */
Result<void> DumpArchive(
    const std::filesystem::path& /*archive*/,
    const std::filesystem::path& /*destination*/) {
    return Unsupported<void>();
}

/**
 * @brief Reject opening an archive without accessing the filesystem.
 * @param path Unused archive path.
 * @return Unsupported operation.
 */
Result<Archive> Archive::Open(const std::filesystem::path& /*path*/) {
    return Unsupported<Archive>();
}

/**
 * @brief Reject archive metadata queries.
 * @param path Unused entry path.
 * @return Unsupported operation.
 */
Result<FileInfo> Archive::GetInfo(const std::filesystem::path& /*path*/) const {
    return Unsupported<FileInfo>();
}

/**
 * @brief Reject archive entry opens.
 * @param path Unused entry path.
 * @return Unsupported operation.
 */
Result<File> Archive::OpenFile(const std::filesystem::path& /*path*/) const {
    return Unsupported<File>();
}

/**
 * @brief Reject archive enumeration.
 * @param directory Unused directory path.
 * @return Unsupported operation.
 */
Result<std::vector<DirectoryEntry>> Archive::List(
    const std::filesystem::path& /*directory*/) const {
    return Unsupported<std::vector<DirectoryEntry>>();
}

/**
 * @brief Reject archive traversal without calling the visitor.
 * @param directory Unused starting path.
 * @param visitor Ignored callback.
 * @return Unsupported operation.
 */
Result<void> Archive::Walk(
    const std::filesystem::path& /*directory*/,
    const EntryVisitor& /*visitor*/) const {
    return Unsupported<void>();
}

/**
 * @brief Preserve the metadata accessor for callers compiled against the public API.
 * @return Borrowed metadata. No file handles can be opened by this backend.
 */
const FileInfo& File::GetInfo() const noexcept {
    return info_;
}

/**
 * @brief Reject positioned reads without touching the destination.
 * @param offset Unused position.
 * @param output Untouched destination.
 * @return Unsupported operation.
 */
Result<std::size_t> File::ReadAt(std::uint64_t /*offset*/, std::span<std::uint8_t> /*output*/)
    const {
    return Unsupported<std::size_t>();
}

/**
 * @brief Reject whole-file reads without allocating a buffer.
 * @param maxBytes Unused size limit.
 * @return Unsupported operation.
 */
Result<std::vector<std::uint8_t>> File::ReadAll(std::size_t /*maxBytes*/) const {
    return Unsupported<std::vector<std::uint8_t>>();
}

/**
 * @brief Report that a mapped view is unavailable.
 * @return Empty optional.
 */
std::optional<std::span<const std::uint8_t>> File::BorrowBytes() const noexcept {
    return std::nullopt;
}

/**
 * @brief Access the inert mount registry.
 * @return Process-wide registry that never accepts a mount.
 */
FileSystem& FileSystem::Instance() {
    static FileSystem instance;
    return instance;
}

/**
 * @brief Reject archive mounts.
 * @param mountPath Unused virtual path.
 * @param archivePath Unused archive path.
 * @return Unsupported operation.
 */
Result<void> FileSystem::MountArchive(
    const std::filesystem::path& /*mountPath*/,
    const std::filesystem::path& /*archivePath*/) {
    return Unsupported<void>();
}

/**
 * @brief Reject native directory mounts.
 * @param mountPath Unused virtual path.
 * @param directory Unused native directory.
 * @return Unsupported operation.
 */
Result<void> FileSystem::MountDirectory(
    const std::filesystem::path& /*mountPath*/,
    const std::filesystem::path& /*directory*/) {
    return Unsupported<void>();
}

/**
 * @brief Reject mount removal.
 * @param mountPath Unused virtual path.
 * @return Unsupported operation.
 */
Result<void> FileSystem::Unmount(const std::filesystem::path& /*mountPath*/) {
    return Unsupported<void>();
}

/**
 * @brief Reject virtual metadata queries, including the root.
 * @param path Unused virtual path.
 * @return Unsupported operation.
 */
Result<FileInfo> FileSystem::GetInfo(const std::filesystem::path& /*path*/) const {
    return Unsupported<FileInfo>();
}

/**
 * @brief Reject virtual file opens.
 * @param path Unused virtual path.
 * @return Unsupported operation.
 */
Result<File> FileSystem::OpenFile(const std::filesystem::path& /*path*/) const {
    return Unsupported<File>();
}

/**
 * @brief Reject virtual positioned reads.
 * @param path Unused virtual path.
 * @param offset Unused position.
 * @param output Untouched destination.
 * @return Unsupported operation.
 */
Result<std::size_t> FileSystem::ReadAt(
    const std::filesystem::path& /*path*/,
    std::uint64_t /*offset*/,
    std::span<std::uint8_t> /*output*/) const {
    return Unsupported<std::size_t>();
}

/**
 * @brief Reject virtual whole-file reads.
 * @param path Unused virtual path.
 * @param maxBytes Unused size limit.
 * @return Unsupported operation.
 */
Result<std::vector<std::uint8_t>> FileSystem::ReadFile(
    const std::filesystem::path& /*path*/,
    std::size_t /*maxBytes*/) const {
    return Unsupported<std::vector<std::uint8_t>>();
}

/**
 * @brief Reject virtual directory enumeration.
 * @param directory Unused directory path.
 * @return Unsupported operation.
 */
Result<std::vector<DirectoryEntry>> FileSystem::List(
    const std::filesystem::path& /*directory*/) const {
    return Unsupported<std::vector<DirectoryEntry>>();
}

/**
 * @brief Reject virtual traversal without calling the visitor.
 * @param directory Unused starting path.
 * @param visitor Ignored callback.
 * @return Unsupported operation.
 */
Result<void> FileSystem::Walk(
    const std::filesystem::path& /*directory*/,
    const EntryVisitor& /*visitor*/) const {
    return Unsupported<void>();
}

}  // namespace XOS::Rof
