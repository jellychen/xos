/**
 * @file elf-reader.cc
 * @brief Bounds-checked decoding of executable ELF32 and ELF64 headers.
 */

#include "process/elf-reader.h"

namespace XOS::MiniOS::Detail {

namespace {

/**
 * @brief Decodes an unaligned unsigned ELF field.
 * @param field First byte of an already checked field.
 * @param length Number of bytes to decode.
 * @param little True if the least significant byte comes first.
 * @return Unsigned field value.
 */
uint64_t Field(const unsigned char* field, size_t length, bool little) noexcept {
    uint64_t value = 0;
    for (size_t index = 0; index < length; ++index) {
        value = (value << 8) | field[little ? length - index - 1 : index];
    }
    return value;
}

}  // namespace

/**
 * @brief Validates the ELF identification, architecture and program table.
 * @param image First file byte.
 * @param size Readable byte length.
 * @param machine Required machine number.
 * @param wide True for ELF64, false for ELF32.
 * @param little True for little-endian ELF.
 * @return True when segment headers are safe to access.
 */
bool ElfReader::Open(
    const unsigned char* image,
    size_t               size,
    unsigned             machine,
    bool                 wide,
    bool                 little,
    bool                 pie) noexcept {
    *this               = {};
    const size_t header = wide ? 64 : 52;
    const size_t stride = wide ? 56 : 32;
    if (size < header || image[0] != 0x7f || image[1] != 'E' || image[2] != 'L' ||
        image[3] != 'F' || image[4] != (wide ? 2 : 1) || image[5] != (little ? 1 : 2) ||
        image[6] != 1 || Field(image + 16, 2, little) != (pie ? 3u : 2u) ||
        Field(image + 18, 2, little) != machine || Field(image + 20, 4, little) != 1 ||
        Field(image + (wide ? 52 : 40), 2, little) != header ||
        Field(image + (wide ? 54 : 42), 2, little) != stride) {
        return false;
    }

    const uint64_t entry  = Field(image + 24, wide ? 8 : 4, little);
    const uint64_t offset = Field(image + (wide ? 32 : 28), wide ? 8 : 4, little);
    const auto     count  = static_cast<size_t>(Field(image + (wide ? 56 : 44), 2, little));

    /*
     * ELF stores the count in a 16-bit field, so even the ELF64 table size cannot overflow.
     */
    if (entry > UINTPTR_MAX || offset > size ||
        count * stride > size - static_cast<size_t>(offset)) {
        return false;
    }

    entry_        = static_cast<uintptr_t>(entry);
    table_offset_ = static_cast<size_t>(offset);
    stride_       = stride;
    count_        = count;
    image_        = image;
    size_         = size;
    wide_         = wide;
    little_       = little;
    return true;
}

/**
 * @brief Decodes a program header after checking its index and PT_LOAD file bounds.
 * @param index Program-header index.
 * @param segment Output record, including type for non-load headers.
 * @return True on success.
 */
bool ElfReader::Read(size_t index, ElfSegment& segment) const noexcept {
    if (index >= count_) {
        return false;
    }

    const unsigned char* record = image_ + table_offset_ + index * stride_;
    const auto           type   = static_cast<uint32_t>(Field(record, 4, little_));
    segment                     = {};
    segment.type_               = type;
    if (type != 1 && type != 3) {
        return true;
    }

    const size_t   word    = wide_ ? 8 : 4;
    const uint64_t offset  = Field(record + (wide_ ? 8 : 4), word, little_);
    const uint64_t address = Field(record + (wide_ ? 16 : 8), word, little_);
    const uint64_t bytes   = Field(record + (wide_ ? 32 : 16), word, little_);
    const uint64_t memory  = Field(record + (wide_ ? 40 : 20), word, little_);
    if (offset > size_ || bytes > size_ - offset || (type == 1 && bytes > memory) ||
        address > UINTPTR_MAX || memory > UINTPTR_MAX) {
        return false;
    }

    segment.flags_   = static_cast<uint32_t>(Field(record + (wide_ ? 4 : 24), 4, little_));
    segment.offset_  = static_cast<size_t>(offset);
    segment.bytes_   = static_cast<size_t>(bytes);
    segment.address_ = static_cast<uintptr_t>(address);
    segment.memory_  = static_cast<uintptr_t>(memory);
    return true;
}

}  // namespace XOS::MiniOS::Detail
