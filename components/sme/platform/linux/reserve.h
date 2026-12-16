/**
 * @file reserve.h
 * @brief Reserve Linux backing storage without faulting every shared page.
 */

#ifndef XOS_SME_PLATFORM_LINUX_RESERVE_H
#define XOS_SME_PLATFORM_LINUX_RESERVE_H

#include <cerrno>
#include <system_error>

#include <fcntl.h>
#include <unistd.h>

namespace XOS::Sme::Detail {

/**
 * @brief Allocate the full extent on filesystems supporting native reservation.
 * @param file Empty service file with exclusive administrative ownership.
 * @param size Exact size in bytes.
 * @return Success, a storage failure, or operation_not_supported for a fallback write.
 */
[[nodiscard]] inline std::error_code ReserveNative(int file, off_t size) noexcept {
    int status;
    do {
        status = posix_fallocate(file, 0, size);
    } while (status == EINTR);
    if (status != ENOSYS && status != EOPNOTSUPP && status != EINVAL) {
        return {status, std::generic_category()};
    }

    return std::make_error_code(std::errc::operation_not_supported);
}

}  // namespace XOS::Sme::Detail

#endif  // XOS_SME_PLATFORM_LINUX_RESERVE_H
