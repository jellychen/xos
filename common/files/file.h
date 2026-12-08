/**
 * @file file.h
 * @brief Owns a regular file and provides blocking I/O over caller-owned buffers.
 */

#ifndef COMMON_FILES_FILE_H
#define COMMON_FILES_FILE_H

#include "file-info.h"
#include "file-transfer.h"
#include "../types/result.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <system_error>

namespace XOS::Common {

/**
 * @brief Access available to a file owner.
 */
enum class FileAccess {
    /**
     * @brief Read-only access.
     */
    READ,
    /**
     * @brief Write-only access at explicit or sequential offsets.
     */
    WRITE,
    /**
     * @brief Read and write access at explicit or sequential offsets.
     */
    READ_WRITE,
    /**
     * @brief Write-only access using the operating system's append operation.
     */
    APPEND,
};

/**
 * @brief Select how opening a path treats existing and missing entries.
 */
enum class FileDisposition {
    /**
     * @brief Requires an existing file and keeps its contents.
     */
    OPEN,
    /**
     * @brief Creates an empty file and fails if the name already exists.
     */
    CREATE_EXCLUSIVE,
    /**
     * @brief Opens an existing file or creates an empty file if missing.
     */
    OPEN_OR_CREATE,
    /**
     * @brief Creates an empty file or truncates an opened regular file.
     */
    CREATE_OR_TRUNCATE,
    /**
     * @brief Requires an existing regular file and truncates it to zero.
     */
    OPEN_TRUNCATED,
};

/**
 * @brief Access, creation and path resolution flags for File::Open().
 */
struct FileOpenOptions {
    /**
     * @brief Access requested for the returned owner.
     */
    FileAccess access_ = FileAccess::READ;

    /**
     * @brief Creation or truncation policy.
     */
    FileDisposition disposition_ = FileDisposition::OPEN;

    /**
     * @brief Reject a link or Windows reparse point in the final path component when true.
     */
    bool no_follow_ = false;

    /**
     * @brief Request timestamp writes on an otherwise read-only or append-only handle.
     */
    bool write_attributes_ = false;

    /**
     * @brief Ask the OS to delete an exclusively created file on last close on Windows.
     * @details Requires CREATE_EXCLUSIVE. Other hosts return operation_not_supported.
     */
    bool delete_on_close_ = false;
};

/**
 * @brief Move-only regular-file owner with an independent logical position.
 * @details Positioned I/O does not change the logical position. Coordinate sequential I/O,
 *          seeking, moving and closing the owner, and any conflicting operations on the file.
 */
class File final {
public:

    /**
     * @brief Native descriptor on POSIX or pointer-sized handle on Windows.
     */
    using Native = std::intptr_t;

    /**
     * @brief Sentinel returned for a closed or moved-from owner.
     */
    static constexpr Native invalid_handle_ = -1;

    /**
     * @brief Origins for a logical seek operation.
     */
    enum class Origin {
        /**
         * @brief Offset from the beginning of the file.
         */
        BEGIN,
        /**
         * @brief Offset from the current logical position.
         */
        CURRENT,
        /**
         * @brief Offset from the current file length.
         */
        END,
    };

    /**
     * @brief Native whole-file lock modes.
     */
    enum class LockMode {
        /**
         * @brief Can coexist with other shared locks.
         */
        SHARED,
        /**
         * @brief Conflicts with other readers and writers taking locks.
         */
        EXCLUSIVE,
    };

    /**
     * @brief Make an empty owner.
     */
    File() noexcept = default;

    /**
     * @brief Transfer the file handle and logical position.
     * @param other Owner to consume.
     */
    File(File&& other) noexcept;

    /**
     * @brief Replace the owned handle and logical position.
     * @param other Owner to consume.
     * @return This instance.
     */
    File& operator=(File&& other) noexcept;

    /**
     * @brief Close the owned handle. Use Close() if its status is required.
     */
    ~File();

    /**
     * @brief Open a regular file with a non-inheritable native handle.
     * @param path Native path, relative or absolute.
     * @param options Access, disposition and final-component resolution policy.
     * @return Owned file, an input error, or the error from the native operation.
     * @details A truncating disposition requires WRITE or READ_WRITE. New files on POSIX use
     *          mode 0600 subject to the process umask. Windows uses inherited directory security.
     */
    [[nodiscard]] static Result<File, std::error_code> Open(
        const std::filesystem::path& path,
        FileOpenOptions              options = {}) noexcept;

    /**
     * @brief Check whether the owner has a live native handle.
     * @return True if an open handle is owned.
     */
    [[nodiscard]] explicit operator bool() const noexcept;

    /**
     * @brief Borrow the native handle for operations such as file mapping.
     * @return Handle valid until ownership changes, or invalid_handle_. Its OS position is
     * unspecified.
     */
    [[nodiscard]] Native GetNativeHandle() const noexcept;

    /**
     * @brief Transfer the native handle to the caller.
     * @return Owned handle the caller must close, or invalid_handle_. Its OS position is
     * unspecified.
     */
    [[nodiscard]] Native TakeNativeHandle() noexcept;

    /**
     * @brief Close once and disarm the owner even when the OS reports a close error.
     * @return Empty status on success or when already closed, or a native close error.
     */
    [[nodiscard]] std::error_code Close() noexcept;

    /**
     * @brief Duplicate the handle without resolving the original path again.
     * @return Non-inheritable handle to the same file, copying the current logical position.
     */
    [[nodiscard]] Result<File, std::error_code> Duplicate() const noexcept;

    /**
     * @brief Read at the current logical position and advance it by the reported byte count.
     * @param output Borrowed writable storage.
     * @return Count from a single native operation, zero at EOF or for empty storage, or an error.
     */
    [[nodiscard]] Result<std::size_t, std::error_code> Read(
        std::span<std::uint8_t> output) noexcept;

    /**
     * @brief Read without changing the logical position.
     * @param offset Nonnegative file offset in bytes.
     * @param output Borrowed writable storage.
     * @return Count from a single native operation, zero at EOF or for empty storage, or an error.
     */
    [[nodiscard]] Result<std::size_t, std::error_code> ReadAt(
        std::int64_t            offset,
        std::span<std::uint8_t> output) const noexcept;

    /**
     * @brief Write at the logical position, or append using the operating system.
     * @param input Borrowed bytes to write.
     * @return Count from a single native operation, or an error. A successful write may be short.
     */
    [[nodiscard]] Result<std::size_t, std::error_code> Write(
        std::span<const std::uint8_t> input) noexcept;

    /**
     * @brief Write without changing the logical position.
     * @param offset Nonnegative file offset in bytes.
     * @param input Borrowed bytes to write.
     * @return Count from a single native operation, operation_not_supported for append owners,
     *         or another error. A successful write may be short.
     */
    [[nodiscard]] Result<std::size_t, std::error_code> WriteAt(
        std::int64_t                  offset,
        std::span<const std::uint8_t> input) const noexcept;

    /**
     * @brief Read until the output is full, EOF is reached, or an error occurs.
     * @param output Borrowed writable storage.
     * @return Count actually read and any terminal error.
     * @details Advances the logical position by the count even if a later call fails.
     */
    [[nodiscard]] FileTransfer ReadBestEffort(std::span<std::uint8_t> output) noexcept;

    /**
     * @brief Read a range without changing the owner's logical position.
     * @param offset Nonnegative first byte offset.
     * @param output Borrowed writable storage.
     * @return Count and terminal error. A short read with an empty error indicates EOF.
     */
    [[nodiscard]] FileTransfer ReadAtBestEffort(std::int64_t offset, std::span<std::uint8_t> output)
        const noexcept;

    /**
     * @brief Write until the input is consumed or a native transfer fails.
     * @param input Borrowed bytes.
     * @return Count actually written and any terminal error.
     * @details Advances the logical position by the count except in append mode. If short
     *          appends require multiple writes, each is a separate native append operation.
     */
    [[nodiscard]] FileTransfer WriteBestEffort(std::span<const std::uint8_t> input) noexcept;

    /**
     * @brief Fill a file range without changing the owner's logical position.
     * @param offset Nonnegative first byte offset.
     * @param input Borrowed bytes.
     * @return Count and terminal error, or unsupported for an append owner.
     */
    [[nodiscard]] FileTransfer WriteAtBestEffort(
        std::int64_t                  offset,
        std::span<const std::uint8_t> input) const noexcept;

    /**
     * @brief Change the owner's logical position without extending the file.
     * @param origin Position from which to apply the change.
     * @param distance Signed byte distance, yielding a nonnegative result.
     * @return New position, operation_not_supported for append owners, or an error.
     */
    [[nodiscard]] Result<std::int64_t, std::error_code> Seek(
        Origin       origin,
        std::int64_t distance) noexcept;

    /**
     * @brief Query the length of the open file.
     * @return Current byte length or an error.
     */
    [[nodiscard]] Result<std::int64_t, std::error_code> GetLength() const noexcept;

    /**
     * @brief Query size and timestamps through the open handle.
     * @return Metadata with unavailable times left empty, or a filesystem error.
     */
    [[nodiscard]] Result<FileInfo, std::error_code> GetInfo() const noexcept;

    /**
     * @brief Update access and modification times through the open handle.
     * @param lastAccessed Wall-clock access time.
     * @param lastModified Wall-clock content modification time.
     * @return Empty status, a time range error, or a native error.
     * @details Requires WRITE, READ_WRITE, or write_attributes_. Storage precision is determined
     *          by the filesystem. The operation leaves the logical file position unchanged.
     */
    [[nodiscard]] std::error_code SetTimes(FileTime lastAccessed, FileTime lastModified)
        const noexcept;

    /**
     * @brief Resize the file without changing the logical position.
     * @param length Nonnegative byte length.
     * @return Empty status, operation_not_supported for append owners, or a native error.
     */
    [[nodiscard]] std::error_code SetLength(std::int64_t length) const noexcept;

    /**
     * @brief Ask the operating system to flush written file data and metadata.
     * @return Empty status or a native I/O error. Requires write or append access.
     */
    [[nodiscard]] std::error_code Flush() const noexcept;

    /**
     * @brief Try to lock the open file, including bytes beyond the current end.
     * @param mode Shared or exclusive lock.
     * @return Empty status, resource_unavailable_try_again for contention,
     *         operation_not_supported, or a native error.
     * @details Does not wait for conflicting locks to be released. Use a readable handle for
     *          shared locks and a writable handle for exclusive locks. On POSIX, locks are
     *          advisory and belong to the process. Closing any descriptor for this file in
     *          the process drops its locks. Windows enforces byte-range locks for ordinary
     *          I/O and associates them with the native handle. File mappings bypass those locks.
     */
    [[nodiscard]] std::error_code Lock(LockMode mode) const noexcept;

    /**
     * @brief Release the whole-file lock using the native locking API.
     * @return Empty status, operation_not_supported, or a native error.
     * @details On Windows, unlock on the same handle used to take the lock.
     */
    [[nodiscard]] std::error_code Unlock() const noexcept;

private:

    friend class MappedFile;

    /**
     * @brief Open through the regular-file backend with the Windows write sharing policy.
     * @param path Native filesystem path.
     * @param options Requested access and creation flags.
     * @param shareWrite Whether other Windows handles may open the path for writing.
     * @return Owned file or a validation or native error.
     */
    static Result<File, std::error_code> OpenWithSharing(
        const std::filesystem::path& path,
        FileOpenOptions              options,
        bool                         shareWrite) noexcept;

    /**
     * @brief Adopt an opened handle with its selected access and logical position.
     * @param handle Native handle transferred to the owner.
     * @param access Access mode granted when opening.
     * @param writeAttributes Whether timestamp mutation is permitted.
     * @param position Logical byte position to start from.
     */
    explicit File(
        Native       handle,
        FileAccess   access,
        bool         writeAttributes,
        std::int64_t position = 0) noexcept;

    /**
     * @brief Check readable access and validate the entire requested byte range.
     * @param offset First byte offset.
     * @param count Number of bytes requested.
     * @return Empty status when the read can proceed.
     */
    std::error_code ValidateRead(std::int64_t offset, std::size_t count) const noexcept;

    /**
     * @brief Check writable positioned access and validate the whole byte range.
     * @param offset First byte offset.
     * @param count Number of bytes requested.
     * @return Empty status when the write can proceed.
     */
    std::error_code ValidateWrite(std::int64_t offset, std::size_t count) const noexcept;

    /**
     * @brief Consume as many bytes as possible after checking access and range limits.
     * @param offset Validated first byte offset, or -1 for native append.
     * @param input Borrowed bytes.
     * @return Count actually written and any terminal error.
     */
    FileTransfer WriteValidatedBestEffort(std::int64_t offset, std::span<const std::uint8_t> input)
        const noexcept;

    /**
     * @brief Owned descriptor or system handle, or invalid_handle_.
     */
    Native handle_ = invalid_handle_;

    /**
     * @brief File access selected on opening.
     */
    FileAccess access_ = FileAccess::READ;

    /**
     * @brief Whether the owner allows writing file attributes.
     */
    bool write_attributes_ = false;

    /**
     * @brief Independent logical byte position, unused in append mode.
     */
    std::int64_t position_ = 0;
};

}  // namespace XOS::Common

#endif  // COMMON_FILES_FILE_H
