/**
 * @file elf-segment.h
 * @brief Normalized fields shared by ELF32 and ELF64 executable loaders.
 */

#ifndef MINIOS_PROCESS_ELF_SEGMENT_H
#define MINIOS_PROCESS_ELF_SEGMENT_H

#include <stddef.h>
#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Decoded program-header fields with matching ELF widths in either byte order.
 */
struct ElfSegment {
    /**
     * @brief Segment type and ELF PF_* permission bits.
     */
    uint32_t type_;
    uint32_t flags_;
    /**
     * @brief File offset and initialized byte count, validated for PT_LOAD.
     */
    size_t offset_;
    size_t bytes_;
    /**
     * @brief Virtual address and total byte length, including zero-filled space.
     */
    uintptr_t address_;
    uintptr_t memory_;
};

}  // namespace XOS::MiniOS::Detail

#endif
