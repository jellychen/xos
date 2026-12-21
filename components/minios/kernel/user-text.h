/**
 * @file user-text.h
 * @brief Bounded user string import across independently mapped pages.
 */

#ifndef MINIOS_KERNEL_USER_TEXT_H
#define MINIOS_KERNEL_USER_TEXT_H

#include "abi/syscall.h"

#include <stddef.h>
#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Copies a literal user string without probing beyond its terminator.
 * @tparam PageSize Permission granularity in bytes.
 * @tparam Reader Maps the current byte to its checked kernel alias or null.
 * @param address User address of the first byte.
 * @param output Kernel buffer with space for the terminator.
 * @param limit Buffer capacity in bytes.
 * @param tooLong Positive error number for a missing terminator.
 * @param reader Acquires one readable span up to the current page boundary.
 * @return Zero for a complete string or negative errno for discarded input.
 */
template <size_t PageSize, typename Reader>
[[nodiscard]] int
CopyUserText(uintptr_t address, char* output, size_t limit, int tooLong, Reader reader) noexcept {
    /*
     * Check each translation once and do not assume that the next page
     * is present or contiguous. A NUL at the last byte completes the copy.
     */
    while (limit) {
        const size_t         room  = PageSize - address % PageSize;
        const size_t         count = limit < room ? limit : room;
        const unsigned char* bytes = reader(address, count);
        if (!bytes) {
            return -Abi::kFault;
        }
        for (size_t i = 0; i < count; ++i) {
            output[i] = static_cast<char>(bytes[i]);
            if (!output[i]) {
                return 0;
            }
        }
        address += count;
        output += count;
        limit -= count;
    }
    return -tooLong;
}

}  // namespace XOS::MiniOS::Detail

#endif
