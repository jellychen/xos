/**
 * @file elf-relocation.h
 * @brief Private ELF64 relocation representation.
 */

#ifndef MINIOS_USER_ELF_RELOCATION_H
#define MINIOS_USER_ELF_RELOCATION_H

#include <stddef.h>
#include <stdint.h>

namespace XOS::MiniOS::Detail::Elf {

/**
 * @brief Relocation with an explicit signed addend.
 */
struct Relocation {
    /**
     * @brief Relocation destination relative to the image base.
     */
    uint64_t target_;

    /**
     * @brief Packed symbol index and relocation type.
     */
    uint64_t info_;

    /**
     * @brief Signed constant included in the relocation.
     */
    int64_t addend_;
};

}  // namespace XOS::MiniOS::Detail::Elf

#endif
