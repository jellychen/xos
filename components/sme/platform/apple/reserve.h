/**
 * @file reserve.h
 * @brief Reserve Apple backing storage without faulting every shared page.
 */

#ifndef XOS_SME_PLATFORM_APPLE_RESERVE_H
#define XOS_SME_PLATFORM_APPLE_RESERVE_H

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
    /*
     * APFS can reserve all blocks without faulting the entire mapping into RAM.
     */
    fstore_t request{};
    request.fst_flags   = F_ALLOCATEALL;
    request.fst_posmode = F_PEOFPOSMODE;
    request.fst_length  = size;
    if (fcntl(file, F_PREALLOCATE, &request) == 0) {
        return ftruncate(file, size) == 0 ? std::error_code{}
                                          : std::error_code(errno, std::generic_category());
    }
    if (errno != ENOTSUP && errno != EINVAL && errno != ENOSYS) {
        return {errno, std::generic_category()};
    }

    return std::make_error_code(std::errc::operation_not_supported);
}

}  // namespace XOS::Sme::Detail

#endif  // XOS_SME_PLATFORM_APPLE_RESERVE_H
