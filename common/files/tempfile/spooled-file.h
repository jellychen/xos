/**
 * @file spooled-file.h
 * @brief Holds temporary bytes in memory until a disk-backed handle is needed.
 */

#ifndef COMMON_FILES_TEMPFILE_SPOOLED_FILE_H
#define COMMON_FILES_TEMPFILE_SPOOLED_FILE_H

#include "named-file.h"

#include <optional>
#include <vector>

namespace XOS::Common::TempFile {

/**
 * @brief Seekable, binary temporary storage with explicit or size-triggered rollover.
 * @details Move-only and intended for one sequence. A successful rollover preserves both the
 *          contents and the file position. A failed operation that triggers rollover leaves
 *          the memory backing intact if no bytes were accepted.
 */
class SpooledFile final {
public:

    /**
     * @brief Create an empty spool, owning the path and string options for deferred use.
     * @param maxSize Maximum in-memory extent. Zero disables automatic rollover.
     * @param options Naming options copied for a future spill.
     */
    explicit SpooledFile(std::size_t maxSize = 0, const NameOptions& options = {});

    /**
     * @brief Transfer the spool, its native file and its cursor.
     * @param other Spool to consume.
     */
    SpooledFile(SpooledFile&& other) noexcept;

    /**
     * @brief Check whether the owner currently uses an on-disk temporary file.
     * @return True after a successful rollover.
     */
    [[nodiscard]] bool IsRolledOver() const noexcept;

    /**
     * @brief Read from the current cursor and advance by the bytes read.
     * @param output Borrowed writable destination.
     * @return Bytes transferred or an error.
     */
    [[nodiscard]] Result<std::size_t, std::error_code> Read(std::span<std::uint8_t> output);

    /**
     * @brief Write at the cursor and advance on success.
     * @param input Borrowed bytes.
     * @return Bytes transferred, including partial progress on disk, or an error if none were
     *         transferred.
     */
    [[nodiscard]] Result<std::size_t, std::error_code> Write(std::span<const std::uint8_t> input);

    /**
     * @brief Move the cursor relative to the selected origin.
     * @param origin Offset reference point.
     * @param offset Signed byte displacement.
     * @return New position or an error.
     */
    [[nodiscard]] Result<std::int64_t, std::error_code> Seek(
        File::Origin origin,
        std::int64_t offset);

    /**
     * @brief Determine the byte length without moving the cursor.
     * @return Current length or an error if closed.
     */
    [[nodiscard]] Result<std::int64_t, std::error_code> GetLength() const noexcept;

    /**
     * @brief Change the byte length, zero-filling growth and preserving the cursor.
     * @param length Nonnegative new extent.
     * @return Empty error on success or the write or allocation error.
     */
    [[nodiscard]] std::error_code Truncate(std::int64_t length);

    /**
     * @brief Persist the current memory contents in a temporary file and preserve the cursor.
     * @return Empty error on success. A failed rollover retains the in-memory state.
     */
    [[nodiscard]] std::error_code Rollover();

    /**
     * @brief Roll over if needed and borrow the native file owner.
     * @return Borrowed handle owner or an error.
     */
    [[nodiscard]] Result<File*, std::error_code> GetFile();

    /**
     * @brief Flush the native file when disk-backed.
     * @return Empty code on success or an I/O error.
     */
    [[nodiscard]] std::error_code Flush() noexcept;

    /**
     * @brief Close the spool and release owned data.
     * @return Empty code on success or a close error.
     */
    [[nodiscard]] std::error_code Close() noexcept;

private:

    /**
     * @brief Prepare a temporary copy at the current cursor while retaining memory storage.
     * @return Staged file or a creation, copying or seek error.
     * @pre The spool is open and still backed by memory.
     */
    [[nodiscard]] Result<NamedFile, std::error_code> StageDisk();

    /**
     * @brief Adopt a staged file and release the previous memory buffer.
     * @param file Temporary file containing the accepted result of the operation.
     */
    void CommitDisk(NamedFile&& file) noexcept;

    /**
     * @brief Owned parent directory used when creating the disk spool.
     */
    std::filesystem::path dir_;

    /**
     * @brief Owned prefix reused if the in-memory spool rolls over to a named file.
     */
    std::string prefix_;

    /**
     * @brief Owned suffix reused if the in-memory spool rolls over to a named file.
     */
    std::string suffix_;

    /**
     * @brief In-memory data retained until rollover succeeds or the spool closes.
     */
    std::vector<std::uint8_t> data_;

    /**
     * @brief Owns the temporary file once rollover has succeeded.
     */
    std::optional<NamedFile> disk_;

    /**
     * @brief Maximum in-memory byte length before a write triggers rollover.
     */
    std::size_t max_size_;

    /**
     * @brief Logical byte offset used for the next read or write.
     */
    std::int64_t position_ = 0;

    /**
     * @brief Whether the spool has released its backing storage and rejects operations.
     */
    bool closed_ = false;
};

/**
 * @brief Construct a binary spool using the Python class naming convention.
 * @param maxSize Maximum in-memory extent, or zero to roll only on demand.
 * @param options Filename options to retain for rollover.
 * @return Move-only spool initialized at length zero.
 */
[[nodiscard]] inline SpooledFile SpooledTemporaryFile(
    std::size_t        maxSize = 0,
    const NameOptions& options = {}) {
    return SpooledFile(maxSize, options);
}

}  // namespace XOS::Common::TempFile

#endif  // COMMON_FILES_TEMPFILE_SPOOLED_FILE_H
