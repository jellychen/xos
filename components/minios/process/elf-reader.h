/**
 * @file elf-reader.h
 * @brief Architecture-independent reader for static ELF executable images.
 */

#ifndef MINIOS_PROCESS_ELF_READER_H
#define MINIOS_PROCESS_ELF_READER_H

#include "process/elf-segment.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Validated ELF header and borrowed view of its program table.
 */
struct ElfReader {
    /**
     * @brief Validates the fixed header and bounds the program table before it can be used.
     * @param image Borrowed bytes retained while reading segments.
     * @param size Length of the file.
     * @param machine Required ELF e_machine.
     * @param wide True for ELF64, false for ELF32.
     * @param little True for little-endian byte order.
     * @param pie Require ET_DYN for interpreter dispatch instead of ET_EXEC.
     * @return True for a supported header.
     */
    [[nodiscard]] bool Open(
        const unsigned char* image,
        size_t               size,
        unsigned             machine,
        bool                 wide,
        bool                 little,
    bool                 pie = false) noexcept;

    /**
     * @brief Decodes one program header and checks readable extents for load records.
     * @param index Program-header index.
     * @param segment Output record.
     * @return True when the record can be represented and any load bytes fit.
     */
    [[nodiscard]] bool Read(size_t index, ElfSegment& segment) const noexcept;

    /**
     * @brief Validated entry address and program table location, stride and record count.
     */
    uintptr_t entry_;
    size_t    table_offset_;
    size_t    stride_;
    size_t    count_;

private:

    /**
     * @brief Borrowed file bytes, readable length and decoded layout flags.
     */
    const unsigned char* image_;
    size_t               size_;
    bool                 wide_;
    bool                 little_;
};

}  // namespace XOS::MiniOS::Detail

#endif
