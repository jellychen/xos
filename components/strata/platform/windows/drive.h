/**
 * @file drive.h
 * @brief Windows handle and namespace semantics shared by Dokany and portable tests.
 */

#ifndef STRATA_PLATFORM_WINDOWS_DRIVE_H
#define STRATA_PLATFORM_WINDOWS_DRIVE_H

#include "../mount-tree.h"

#include <atomic>
#include <mutex>

namespace XOS::Strata::Platform {

/**
 * @brief NT create dispositions, in the order specified by NtCreateFile.
 */
enum class Disposition : unsigned {
    /**
     * @brief Replace an existing file or create a new one.
     */
    SUPERSEDE,

    /**
     * @brief Require an existing name.
     */
    OPEN,

    /**
     * @brief Require a previously unused name.
     */
    CREATE,

    /**
     * @brief Open an existing object or create it.
     */
    OPEN_IF,

    /**
     * @brief Truncate an existing file.
     */
    OVERWRITE,

    /**
     * @brief Truncate or create a file.
     */
    OVERWRITE_IF
};

/**
 * @brief Translate a mounted Windows session into operations on one live volume.
 */
class Drive {
public:

    /**
     * @brief Borrow the volume until all callbacks have returned.
     * @param volume Attached, exclusively mounted workspace.
     */
    explicit Drive(MountTree& volume) noexcept : volume_(volume) {
    }

    /**
     * @brief Apply create semantics and retain the opened identity across renames.
     * @param path Absolute UTF-8 volume path.
     * @param action NT open or overwrite policy.
     * @param writable Whether the request permits writing file data.
     * @param fileOnly Reject directories for this request.
     * @param directory Required directory on input, actual type on success.
     * @param existed Receives whether the name was already present on success.
     * @return Open descriptor or minus one with errno set.
     */
    int Open(
        const std::string& path,
        Disposition        action,
        bool               writable,
        bool               fileOnly,
        bool&              directory,
        bool&              existed);

    /**
     * @brief Write at an explicit offset, at EOF, or within a memory-mapped range.
     * @param fd Live Strata descriptor.
     * @param data Bytes supplied by the driver.
     * @param count Requested byte count.
     * @param offset Starting file offset, ignored for append.
     * @param append Use the current EOF under the engine lock.
     * @param paging Clip writes to the current logical length.
     * @return Bytes written or minus one with errno set.
     */
    std::int64_t Write(
        int          fd,
        const void*  data,
        std::size_t  count,
        std::int64_t offset,
        bool         append,
        bool         paging);

    /**
     * @brief Set EOF or shrink an allocation without extending logical data on reservation.
     * @param fd Live Strata descriptor.
     * @param bytes Requested length in bytes.
     * @param allocation True for an allocation hint and false for an explicit EOF change.
     * @return Zero on success or minus one with errno set.
     */
    int Resize(int fd, std::int64_t bytes, bool allocation);

    /**
     * @brief Move a still-linked object to a new path, optionally replacing a file.
     * @param fd Source descriptor, never a stale path from a prior open.
     * @param destination Absolute UTF-8 destination.
     * @param replace Permit atomic replacement of an existing regular file.
     * @return Zero on success or minus one with errno set.
     */
    int Move(int fd, const std::string& destination, bool replace);

    /**
     * @brief Validate a pending delete or execute it at cleanup.
     * @param fd Descriptor retained through cleanup and late paging requests.
     * @param directory True for a directory request.
     * @param commit Perform deletion only during cleanup.
     * @return Zero on success or minus one with errno set.
     */
    int Remove(int fd, bool directory, bool commit);

    /**
     * @brief Remember the first failure in a driver callback with no return value.
     * @param error Nonzero errno from cleanup or close.
     */
    void Record(int error) noexcept;

    /**
     * @brief Synchronize one open file's workspace or drain the complete mount.
     * @param fd Mount file descriptor, or -1 for volume flush and shutdown.
     * @return Zero on success or minus one with errno set.
     */
    int Flush(int fd = -1);

    /**
     * @brief Volume used directly by single-operation callbacks.
     */
    MountTree& volume_;

private:

    /**
     * @brief Serialize multi-step namespace decisions across driver threads.
     */
    std::mutex names_;

    /**
     * @brief First cleanup error, sticky until this mount ends.
     */
    std::atomic<int> error_{0};
};

}

#endif
