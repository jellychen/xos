/**
 * @file elf-symbol.h
 * @brief Private ELF64 symbol representation.
 */
#ifndef MINIOS_USER_ELF_SYMBOL_H
#define MINIOS_USER_ELF_SYMBOL_H

#include <stddef.h>
#include <stdint.h>

namespace XOS::MiniOS::Detail::Elf {

/**
 * @brief Dynamic symbol record.
 */
struct Symbol {
    uint32_t name_;
    uint8_t  info_, visibility_;
    uint16_t section_;
    uint64_t address_, size_;
};

}  // namespace XOS::MiniOS::Detail::Elf

#endif
