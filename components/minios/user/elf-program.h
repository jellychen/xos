/**
 * @file elf-program.h
 * @brief Private ELF64 program representation.
 */

#ifndef MINIOS_USER_ELF_PROGRAM_H
#define MINIOS_USER_ELF_PROGRAM_H

#include <stddef.h>
#include <stdint.h>

namespace XOS::MiniOS::Detail::Elf {

/**
 * @brief ELF64 program header decoded from the private file snapshot.
 */
struct Program {
    /**
     * @brief Segment kind controlling loading behavior.
     */
    uint32_t type_;

    /**
     * @brief Access and execution permission bits.
     */
    uint32_t flags_;

    /**
     * @brief File byte offset of the segment.
     */
    uint64_t offset_;

    /**
     * @brief Requested virtual address.
     */
    uint64_t address_;

    /**
     * @brief Physical address retained for binary layout.
     */
    uint64_t physical_;

    /**
     * @brief File-backed byte length.
     */
    uint64_t bytes_;

    /**
     * @brief In-memory byte length including zero fill.
     */
    uint64_t memory_;

    /**
     * @brief Required alignment in bytes.
     */
    uint64_t alignment_;
};

}  // namespace XOS::MiniOS::Detail::Elf

#endif
