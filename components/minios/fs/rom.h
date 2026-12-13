/**
 * @file rom.h
 * @brief Immutable system-image files exposed through the /bin mount.
 */

#ifndef MINIOS_FS_ROM_H
#define MINIOS_FS_ROM_H

#include "abi/program.h"

#include <stddef.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Borrowed view of one read-only system file.
 */
struct RomFile {
    /**
     * @brief NUL-terminated basename.
     */
    const char* name_;

    /**
     * @brief Immutable bytes from the boot image.
     */
    const unsigned char* bytes_;

    /**
     * @brief One byte past the file end.
     */
    const unsigned char* end_;

    /**
     * @brief Entry selected by diagnostic multicall programs.
     */
    Abi::Program launch_;

    /**
     * @brief True when this file entry permits execution.
     */
    bool executable_;

    /**
     * @brief True when the executable uses the AArch64 compatibility user ABI.
     */
    bool compat_abi_;

    /**
     * @brief Measures the linker-delimited file contents.
     * @return Logical byte size.
     */
    [[nodiscard]] size_t Size() const noexcept;
};

/**
 * @brief Validates and publishes the immutable /bin directory at boot.
 * @param image Borrowed, kernel-only boot image reservation.
 * @param capacity Maximum readable bytes in the reservation.
 * @return True for a fully valid image; failure leaves /bin empty.
 */
[[nodiscard]] bool MountRomFiles(const unsigned char* image, size_t capacity) noexcept;

/**
 * @brief Gets one immutable file by its directory index.
 * @param index Directory entry number.
 * @return Stable file pointer or null at the end of the mount.
 */
[[nodiscard]] const RomFile* GetRomFile(unsigned index) noexcept;

/**
 * @brief Finds a file name in the immutable mount.
 * @param name NUL-terminated basename.
 * @return File index or -1 when absent.
 */
[[nodiscard]] int FindRomFile(const char* name) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
