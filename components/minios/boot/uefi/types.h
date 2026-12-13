/**
 * @file types.h
 * @brief Fundamental UEFI AArch64 ABI types used before exiting boot services.
 */

#ifndef MINIOS_BOOT_UEFI_TYPES_H
#define MINIOS_BOOT_UEFI_TYPES_H

#include <stddef.h>
#include <stdint.h>

namespace XOS::MiniOS::Efi {

using Status = uint64_t;
using Handle = void*;

constexpr Status   kError              = 1ull << 63;
constexpr Status   kLoadError          = kError | 1;
constexpr Status   kInvalidParameter   = kError | 2;
constexpr Status   kBufferTooSmall     = kError | 5;
constexpr Status   kNotFound           = kError | 14;
constexpr uint32_t kLoaderData         = 2;
constexpr uint32_t kAllocateMaxAddress = 1;
constexpr uint32_t kAllocateAddress    = 2;
constexpr size_t   kPageBytes          = 4096;

/**
 * @brief UEFI protocol or configuration-table identifier.
 */
struct Guid {
    /**
     * @brief First GUID field in native order.
     */
    uint32_t first_;

    /**
     * @brief Second GUID field in native order.
     */
    uint16_t second_;

    /**
     * @brief Third GUID field in native order.
     */
    uint16_t third_;

    /**
     * @brief Remaining fields in byte order.
     */
    uint8_t rest_[8];
};

/**
 * @brief Tests the high-bit EFI error convention.
 * @param status Firmware status.
 * @return True when the result is an error.
 */
[[nodiscard]] constexpr bool Failed(Status status) noexcept {
    return (status & kError) != 0;
}

/**
 * @brief Compares two binary GUIDs.
 * @param left First identifier.
 * @param right Second identifier.
 * @return True when all fields match.
 */
[[nodiscard]] inline bool Matches(const Guid& left, const Guid& right) noexcept {
    if (left.first_ != right.first_ || left.second_ != right.second_ ||
        left.third_ != right.third_) {
        return false;
    }
    for (unsigned index = 0; index < sizeof(left.rest_); ++index) {
        if (left.rest_[index] != right.rest_[index]) {
            return false;
        }
    }
    return true;
}

}  // namespace XOS::MiniOS::Efi

#endif
