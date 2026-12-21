/**
 * @file driver-page.h
 * @brief Privileged single-page code slot in the shared kernel image.
 */

#ifndef MINIOS_ARCH_ARM64_DRIVER_PAGE_H
#define MINIOS_ARCH_ARM64_DRIVER_PAGE_H

#include <stddef.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Copies trusted code to a non-executable page before publishing it read-only.
 * @return Address of the protected slot or null if busy or too large.
 */
[[nodiscard]] const unsigned char* PublishDriverPage(
    const unsigned char* bytes,
    size_t               size) noexcept;

/**
 * @brief Revokes execute permission before erasing the unregistered module.
 */
void RetireDriverPage() noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
