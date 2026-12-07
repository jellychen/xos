/**
 * @file posix-file-metadata.cc
 * @brief Captures Linux and macOS file metadata without following symbolic links.
 */

#include "../../files/file-snapshot.h"

#include <cerrno>
#include <sys/stat.h>

namespace XOS::Platform::Internal {
namespace {

namespace fs = std::filesystem;

/**
 * @brief Maps the native mode of a POSIX entry without following symbolic links.
 * @param mode File type and permission bits from lstat.
 * @return A portable type for file event classification.
 */
fs::file_type FileType(mode_t mode) {
    switch (mode & S_IFMT) {
    case S_IFREG:  return fs::file_type::regular;
    case S_IFDIR:  return fs::file_type::directory;
    case S_IFLNK:  return fs::file_type::symlink;
    case S_IFBLK:  return fs::file_type::block;
    case S_IFCHR:  return fs::file_type::character;
    case S_IFIFO:  return fs::file_type::fifo;
    case S_IFSOCK: return fs::file_type::socket;
    default:       return fs::file_type::unknown;
    }
}

}  // namespace

/**
 * @brief Captures identity, times, size and permissions in one POSIX metadata query.
 * @param path Absolute path under observation.
 * @param error Receives the native failure when the path could not be read.
 * @return Entry metadata or an empty optional on failure.
 */
std::optional<FileEntry> ReadFileMetadata(const fs::path& path, std::error_code& error) {
    struct stat info{};
    if (lstat(path.c_str(), &info) != 0) {
        error = std::error_code(errno, std::generic_category());
        return std::nullopt;
    }
    const auto type = FileType(info.st_mode);
    FileEntry  entry{type, static_cast<fs::perms>(info.st_mode & 07777)};
    entry.identity_ = std::array<std::uintmax_t, 2>{
        static_cast<std::uintmax_t>(info.st_dev), static_cast<std::uintmax_t>(info.st_ino)};
#if defined(__APPLE__)
    const auto& modified = info.st_mtimespec;
    const auto& changed  = info.st_ctimespec;
#else
    const auto& modified = info.st_mtim;
    const auto& changed  = info.st_ctim;
#endif
    if (type == fs::file_type::regular) {
        entry.modified_ = {modified.tv_sec, modified.tv_nsec};
        entry.size_     = static_cast<std::uintmax_t>(info.st_size);
    }
    if (type != fs::file_type::directory) {
        entry.changed_ = std::array<std::intmax_t, 2>{changed.tv_sec, changed.tv_nsec};
    }
    return entry;
}

}  // namespace XOS::Platform::Internal
