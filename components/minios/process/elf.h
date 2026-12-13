/**
 * @file elf.h
 * @brief ELF image loading into a newly allocated user address space.
 */

#ifndef MINIOS_PROCESS_ELF_H
#define MINIOS_PROCESS_ELF_H

#include "arch/arm64/mmu.h"

namespace XOS::MiniOS::Detail {

/*
 * Large static interpreters occupy sparse tables at the top of the extended arena.
 */
constexpr uintptr_t kLargeImageBase = kExtendedMapEnd - 16 * 1024 * 1024;

/**
 * @brief ELF addresses and metadata available to the process startup convention.
 */
struct ElfImage {
    /**
     * @brief Validated executable entry.
     */
    uintptr_t entry_;

    /**
     * @brief Mapped program header table, or zero when not mapped by PT_LOAD.
     */
    uintptr_t phdr_;

    /**
     * @brief Number of 56-byte ELF64 program headers.
     */
    size_t phnum_;
};

/**
 * @brief Loads a static AArch64 ELF executable with separate RW and RX pages.
 * @param space Inactive empty address space. A failed load leaves it empty.
 * @param image Borrowed ELF image bytes.
 * @param size Total image bytes.
 * @param compatAbi True for a compatibility executable with a supported low or legacy load base.
 * @param info Receives entry and program-header information.
 * @return Zero or a negative ABI error.
 */
[[nodiscard]] int LoadElf(
    AddressSpace&        space,
    const unsigned char* image,
    size_t               size,
    bool                 compatAbi,
    ElfImage&            info) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
