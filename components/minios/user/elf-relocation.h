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
    uint64_t target_, info_;
    int64_t  addend_;
};

}  // namespace XOS::MiniOS::Detail::Elf

#endif
