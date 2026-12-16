/**
 * @file dev-file.h
 * @brief Scoped live file access for the C++ workspace API.
 */

#ifndef STRATA_FS_DEV_FILE_H
#define STRATA_FS_DEV_FILE_H

#include "dev.h"

#include <span>
#include <string_view>

namespace XOS::Strata::Dev {

class Workspace;

/**
 * @brief Own one live descriptor and borrow its workspace until destruction.
 * @details Use a separate object per independent cursor. Finish all I/O before
 * Close or destruction. Check Close explicitly so deferred errors can be retried.
 */
class File {
public:

    /**
     * @brief Create a closed descriptor bound to one workspace.
     * @param workspace Owner that must outlive this object.
     */
    explicit File(Workspace& workspace) noexcept;

    /**
     * @brief Attempt to close any remaining descriptor without reporting errors.
     */
    ~File();

    File(const File&)            = delete;
    File& operator=(const File&) = delete;

    /**
     * @brief Open a file using POSIX flags, preserving an already open descriptor.
     * @param path Absolute name inside the volume.
     * @param flags Open flags such as O_CREAT | O_RDWR.
     * @param mode Permissions for a new file.
     * @return SUCCESS, BUSY for an existing handle or a storage error.
     */
    [[nodiscard]] Status Open(const std::string& path, int flags = O_RDONLY, int mode = 0644) {
        if (IsOpen()) {
            return Status::BUSY;
        }
        fd_ = volume_.Open(path, flags, mode);
        return IsOpen() ? Status::SUCCESS : Detail::Failure();
    }

    /**
     * @brief Check whether this object owns a descriptor.
     * @return True after successful open and before successful close.
     */
    [[nodiscard]] bool IsOpen() const noexcept {
        return fd_ >= 0;
    }

    /**
     * @brief Drain this writer and release the descriptor. Closing a closed handle is safe.
     * @return SUCCESS or a deferred error. A failed close keeps the descriptor for retry.
     */
    [[nodiscard]] Status Close() {
        if (IsOpen() && volume_.Close(fd_) < 0) {
            return Detail::Failure();
        }
        fd_ = -1;
        return Status::SUCCESS;
    }

    /**
     * @brief Read at the current cursor and advance by the number of bytes read.
     * @param output Borrowed destination.
     * @param copied Receives the transferred count, zero at EOF or on error.
     * @return SUCCESS or a storage error.
     */
    [[nodiscard]] Status Read(std::span<unsigned char> output, std::size_t& copied) {
        return Transfer(volume_.Read(fd_, output.data(), output.size()), copied);
    }

    /**
     * @brief Read without moving the cursor.
     * @param offset Nonnegative byte offset.
     * @param output Borrowed destination.
     * @param copied Receives the transferred count, zero at EOF or on error.
     * @return SUCCESS or a storage error.
     */
    [[nodiscard]] Status
    ReadAt(std::int64_t offset, std::span<unsigned char> output, std::size_t& copied) const {
        return Transfer(volume_.Pread(fd_, output.data(), output.size(), offset), copied);
    }

    /**
     * @brief Write at the cursor, respecting append mode and the configured buffering policy.
     * @param input Borrowed source bytes.
     * @param written Receives the actual byte count or zero on failure.
     * @return SUCCESS for an accepted transfer or a storage error.
     */
    [[nodiscard]] Status Write(std::span<const unsigned char> input, std::size_t& written) {
        return Transfer(volume_.Write(fd_, input.data(), input.size()), written);
    }

    /**
     * @brief Write text without a terminator or an intermediate allocation.
     * @param text Borrowed bytes, including embedded zeroes.
     * @param written Receives the actual byte count or zero on failure.
     * @return SUCCESS for an accepted transfer or a storage error.
     */
    [[nodiscard]] Status Write(std::string_view text, std::size_t& written) {
        return Transfer(volume_.Write(fd_, text.data(), text.size()), written);
    }

    /**
     * @brief Replace a range without moving the cursor.
     * @param offset Nonnegative byte offset.
     * @param input Borrowed source bytes.
     * @param written Receives the actual byte count or zero on failure.
     * @return SUCCESS for an accepted transfer or a storage error.
     */
    [[nodiscard]] Status
    WriteAt(std::int64_t offset, std::span<const unsigned char> input, std::size_t& written) {
        return Transfer(volume_.Pwrite(fd_, input.data(), input.size(), offset), written);
    }

    /**
     * @brief Shrink or extend the open file, filling any new range with zeros.
     * @param size Requested byte length.
     * @return SUCCESS or a storage error.
     */
    [[nodiscard]] Status Truncate(std::int64_t size) {
        return volume_.Ftruncate(fd_, size) == 0 ? Status::SUCCESS : Detail::Failure();
    }

    /**
     * @brief Wait for this descriptor's durability boundary, including pending metadata.
     * @return SUCCESS or a storage error.
     */
    [[nodiscard]] Status Sync() {
        return volume_.Fsync(fd_) == 0 ? Status::SUCCESS : Detail::Failure();
    }

private:

    /**
     * @brief Convert a POSIX transfer without discarding a successful short count.
     * @param result Signed result returned by the volume.
     * @param count Receives the count or zero on error.
     * @return Typed status for this transfer.
     */
    static Status Transfer(std::int64_t result, std::size_t& count) noexcept {
        count = result < 0 ? 0 : static_cast<std::size_t>(result);
        return result < 0 ? Detail::Failure() : Status::SUCCESS;
    }

    /**
     * @brief Borrowed workspace volume.
     */
    Volume& volume_;

    /**
     * @brief Private live descriptor, negative when closed.
     */
    int fd_ = -1;
};

}

#endif
