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
    uint32_t type_, flags_;
    uint64_t offset_, address_, physical_, bytes_, memory_, alignment_;
};

}  // namespace XOS::MiniOS::Detail::Elf

#endif
