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
    /**
     * @brief Symbol name offset in the string table.
     */
    uint32_t name_;

    /**
     * @brief Packed binding and symbol type.
     */
    uint8_t info_;

    /**
     * @brief Visibility bits controlling external lookup.
     */
    uint8_t visibility_;

    /**
     * @brief Section index or special definition marker.
     */
    uint16_t section_;

    /**
     * @brief Symbol value before relocation.
     */
    uint64_t address_;

    /**
     * @brief Symbol extent in bytes.
     */
    uint64_t size_;
};

}  // namespace XOS::MiniOS::Detail::Elf

#endif
