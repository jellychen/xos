/**
 * @file file-transfer.h
 * @brief Reports file I/O progress together with its terminal status.
 */

#ifndef COMMON_FILES_FILE_TRANSFER_H
#define COMMON_FILES_FILE_TRANSFER_H

#include <cstddef>
#include <system_error>

namespace XOS::Common {

/**
 * @brief Outcome of an I/O request that can span multiple native transfers.
 */
struct FileTransfer {
    /**
     * @brief Number of leading bytes actually transferred.
     */
    std::size_t bytes_ = 0;

    /**
     * @brief Terminal I/O error, if any. Reaching EOF during a read is successful.
     */
    std::error_code error_{};

    /**
     * @brief Check whether the full requested range was transferred successfully.
     * @param requested Number of bytes in the original request.
     * @return True if the transfer reached that count without an error.
     */
    [[nodiscard]] bool IsComplete(std::size_t requested) const noexcept {
        return !error_ && bytes_ == requested;
    }
};

}  // namespace XOS::Common

#endif  // COMMON_FILES_FILE_TRANSFER_H
