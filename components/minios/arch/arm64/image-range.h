/**
 * @file image-range.h
 * @brief Initial file bytes for a private mapping in an unpublished address space.
 */

#ifndef MINIOS_ARCH_ARM64_IMAGE_RANGE_H
#define MINIOS_ARCH_ARM64_IMAGE_RANGE_H

#include <stddef.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Borrows validated kernel bytes only for the duration of a mapping request.
 */
struct ImageRange {
    /**
     * @brief First initialized byte of the executable segment.
     */
    const unsigned char* data_;

    /**
     * @brief Number of source bytes available for copying.
     */
    size_t size_;

    /**
     * @brief Zero-filled prefix before the first byte in the first page.
     */
    size_t offset_;
};

}  // namespace XOS::MiniOS::Detail

#endif
