/**
 * @file posix.h
 * @brief Session-local paths, descriptor duplication and POSIX-style file access.
 */

#ifndef STRATA_FS_POSIX_H
#define STRATA_FS_POSIX_H

#include "volume.h"

#include <map>
#include <mutex>

namespace XOS::Strata {

/**
 * @brief Session-relative path sentinel independent of native descriptor numbering.
 */
inline constexpr int kWorkingDirectory = -100;

/**
 * @brief A session borrows a volume and owns its own descriptor namespace and umask.
 */
class Posix {
public:

    /**
     * @brief Borrow a volume and begin in its root directory.
     * @param volume Attached volume which must outlive this session.
     */
    explicit Posix(Volume& volume) noexcept;

    /**
     * @brief Close the last reference to each private file description.
     */
    ~Posix();

    /**
     * @brief Open relative to the working directory.
     * @param path Absolute or session-relative path.
     * @param flags POSIX open flags.
     * @param mode Requested permission bits.
     * @return Session descriptor or minus one with errno.
     */
    [[nodiscard]] int Open(const std::string& path, int flags, int mode = 0644);

    /**
     * @brief Open under a directory after applying the session creation mask.
     * @param dir Directory descriptor or kWorkingDirectory.
     * @param path Absolute or session-relative path.
     * @param flags POSIX open flags.
     * @param mode Requested permission bits.
     * @return Session descriptor or minus one with errno.
     */
    [[nodiscard]] int OpenAt(int dir, const std::string& path, int flags, int mode = 0644);

    /**
     * @brief Release one reference to an open file description.
     * @param fd Private session descriptor.
     * @return Zero on success or minus one with errno.
     */
    [[nodiscard]] int Close(int fd);

    /**
     * @brief Duplicate a descriptor while sharing its file offset.
     * @param fd Private session descriptor.
     * @return Lowest available descriptor or minus one with errno.
     */
    [[nodiscard]] int Dup(int fd);

    /**
     * @brief Atomically replace another descriptor in the session.
     * @param fd Private session descriptor.
     * @param target Destination session descriptor.
     * @return Destination descriptor or minus one with errno.
     */
    [[nodiscard]] int Dup2(int fd, int target);

    /**
     * @brief Pin a directory description so subsequent relative paths follow renames.
     * @param path Absolute or session-relative path.
     * @return Zero on success or minus one with errno.
     */
    [[nodiscard]] int Chdir(const std::string& path);

    /**
     * @brief Resolve the current working directory, including ancestor moves.
     * @param path Receives the current absolute path.
     * @return Zero on success or minus one with errno.
     */
    [[nodiscard]] int Getcwd(std::string& path) const;

    /**
     * @brief Change the permission mask for subsequent creations.
     * @param mask Permission bits to suppress.
     * @return Previous mask.
     */
    [[nodiscard]] int Umask(int mask);

    /**
     * @brief Remove a file or an empty directory.
     * @param dir Directory descriptor or kWorkingDirectory.
     * @param path Absolute or session-relative path.
     * @param directory Select directory removal.
     * @return Zero on success or minus one with errno.
     */
    [[nodiscard]] int UnlinkAt(int dir, const std::string& path, bool directory);

    /**
     * @brief Move a name between two directories.
     * @param dir Directory descriptor or kWorkingDirectory.
     * @param path Absolute or session-relative path.
     * @param targetDir Destination directory descriptor.
     * @param destination Target name.
     * @return Zero on success or minus one with errno.
     */
    [[nodiscard]] int
    RenameAt(int dir, const std::string& path, int targetDir, const std::string& destination);

    /**
     * @brief Read and advance the shared offset.
     * @param fd Private session descriptor.
     * @param data Writable output buffer.
     * @param size Requested bytes.
     * @return Byte count or position, or minus one with errno.
     */
    [[nodiscard]] std::int64_t Read(int fd, void* data, std::size_t size);

    /**
     * @brief Write and advance the shared offset.
     * @param fd Private session descriptor.
     * @param data Borrowed input buffer.
     * @param size Input size in bytes.
     * @return Byte count or position, or minus one with errno.
     */
    [[nodiscard]] std::int64_t Write(int fd, const void* data, std::size_t size);

    /**
     * @brief Read without advancing the shared offset.
     * @param fd Private session descriptor.
     * @param data Writable output buffer.
     * @param size Requested bytes.
     * @param offset Absolute byte position.
     * @return Byte count or position, or minus one with errno.
     */
    [[nodiscard]] std::int64_t Pread(int fd, void* data, std::size_t size, std::int64_t offset);

    /**
     * @brief Write without advancing the shared offset.
     * @param fd Private session descriptor.
     * @param data Borrowed input buffer.
     * @param size Input size in bytes.
     * @param offset Absolute byte position.
     * @return Byte count or position, or minus one with errno.
     */
    [[nodiscard]] std::int64_t
    Pwrite(int fd, const void* data, std::size_t size, std::int64_t offset);

    /**
     * @brief Reposition the shared offset.
     * @param fd Private session descriptor.
     * @param offset Signed displacement.
     * @param origin SEEK_SET, SEEK_CUR or SEEK_END.
     * @return Byte count or position, or minus one with errno.
     */
    [[nodiscard]] std::int64_t Lseek(int fd, std::int64_t offset, int origin);

    /**
     * @brief Flush the backing file.
     * @param fd Private session descriptor.
     * @return Zero on success or minus one with errno.
     */
    [[nodiscard]] int Fsync(int fd);

    /**
     * @brief Read metadata through a descriptor.
     * @param fd Private session descriptor.
     * @param info Receives inode metadata.
     * @return Zero on success or minus one with errno.
     */
    [[nodiscard]] int Fstat(int fd, Version& info);

    /**
     * @brief Resize a writable description.
     * @param fd Private session descriptor.
     * @param size New size in bytes.
     * @return Zero on success or minus one with errno.
     */
    [[nodiscard]] int Ftruncate(int fd, std::int64_t size);

    /**
     * @brief Create a directory under a directory descriptor.
     * @param dir Directory descriptor or kWorkingDirectory.
     * @param path Absolute or session-relative path.
     * @param mode Requested permissions.
     * @return Zero on success or minus one with errno.
     */
    [[nodiscard]] int MkdirAt(int dir, const std::string& path, int mode = 0755);

    /**
     * @brief Resolve metadata under a directory descriptor.
     * @param dir Directory descriptor or kWorkingDirectory.
     * @param path Absolute or session-relative path.
     * @param info Receives inode metadata.
     * @return Zero on success or minus one with errno.
     */
    [[nodiscard]] int FstatAt(int dir, const std::string& path, Version& info);

    /**
     * @brief Publish new permission bits.
     * @param path Absolute or session-relative path.
     * @param mode New permission bits.
     * @return Zero on success or minus one with errno.
     */
    [[nodiscard]] int Chmod(const std::string& path, int mode);

    /**
     * @brief Resize a regular file by name.
     * @param path Absolute or session-relative path.
     * @param size New size in bytes.
     * @return Zero on success or minus one with errno.
     */
    [[nodiscard]] int Truncate(const std::string& path, std::int64_t size);

    /**
     * @brief Read a directory listing.
     * @param path Absolute or session-relative path.
     * @param names Receives basenames in lexical order.
     * @return Zero on success or minus one with errno.
     */
    [[nodiscard]] int Readdir(const std::string& path, std::vector<std::string>& names);

private:

    /**
     * @brief Translate one private descriptor under the session mutex.
     * @param fd Private session descriptor.
     * @return Borrowed volume handle or minus one with errno.
     */
    [[nodiscard]] int Handle(int fd) const;

    /**
     * @brief Find the first available descriptor in sorted order.
     * @return Free descriptor number or minus one with errno.
     */
    [[nodiscard]] int Free() const;

    /**
     * @brief Reject missing or non-directory intermediate components.
     * @param name Absolute canonical path.
     * @return Zero on success or minus one with errno.
     */
    [[nodiscard]] int Directory(const std::string& name) const;

    /**
     * @brief Resolve dot components without escaping the volume root.
     * @param dir Directory descriptor or kWorkingDirectory.
     * @param path Absolute or session-relative path.
     * @param name Receives an absolute path.
     * @return Zero on success or minus one with errno.
     */
    [[nodiscard]] int Resolve(int dir, const std::string& path, std::string& name) const;

    /**
     * @brief Session lock, borrowed volume and private to shared descriptor mapping.
     */
    mutable std::recursive_mutex mutex_;
    Volume&                      volume_;
    std::map<int, int>           files_;

    /**
     * @brief Open working directory or minus one for root, and nine-bit creation mask.
     */
    int cwd_  = -1;
    int mask_ = 0022;
};

}

#endif
