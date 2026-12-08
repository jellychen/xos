/**
 * @file elf.cc
 * @brief Validated loading of static ELF64 program segments for AArch64.
 */

#include "process/elf.h"

#include "abi/syscall.h"

namespace XOS::MiniOS::Detail {
namespace {

/**
 * @brief One validated, page-aligned load range from an ELF program header.
 */
struct Segment {
    /**
     * @brief First virtual address.
     */
    uintptr_t address_;
    /**
     * @brief Page-aligned beginning of the mapping.
     */
    uintptr_t base_;
    /**
     * @brief Number of frames, including a possible zero-filled tail.
     */
    size_t pages_;
    /**
     * @brief Byte offset of initialized data in the executable.
     */
    size_t offset_;
    /**
     * @brief Initialized bytes present in the file.
     */
    size_t bytes_;
    /**
     * @brief Final permission for the full page range.
     */
    MemoryAccess access_;
};

/**
 * @brief Decodes an unsigned little-endian field from a validated ELF record.
 * @param field First byte of the field.
 * @param length Number of bytes to read.
 * @return Decoded integer.
 */
uint64_t ReadField(const unsigned char* field, unsigned length) noexcept {
    uint64_t result = 0;
    for (unsigned index = length; index != 0; --index) {
        result = (result << 8) | field[index - 1];
    }
    return result;
}

/**
 * @brief Rejects intersecting page mappings so each load occupies its own pages.
 * @param first New segment.
 * @param second Previously validated segment.
 * @return True if the page ranges overlap.
 */
bool Overlaps(const Segment& first, const Segment& second) noexcept {
    return first.base_ < second.base_ + second.pages_ * kUserPage &&
           second.base_ < first.base_ + first.pages_ * kUserPage;
}

/**
 * @brief Checks whether ELF pages may use a given user aperture.
 * @param base Beginning of a 2 MiB aperture.
 * @param linuxAbi True for Linux ELF startup.
 * @return True for a supported base that cannot overlap board hardware.
 */
bool SupportsBase(uintptr_t base, bool linuxAbi) noexcept {
    if (!linuxAbi) {
        return base == kUserBase;
    }
    return base == kCompatUserBase || (base >= kCompatLowFirst && base < kCompatLowEnd);
}

}  // namespace

/**
 * @brief Validates all load records before mapping, then copies each initialized image extent.
 * @param space Empty destination address space.
 * @param image Borrowed ELF file.
 * @param size Number of readable file bytes.
 * @param linuxAbi True for a Linux executable.
 * @param info Output metadata for process startup.
 * @return Zero, ENOEXEC for bad format, or ENOMEM for unavailable frames.
 */
int LoadElf(
    AddressSpace&        space,
    const unsigned char* image,
    size_t               size,
    bool                 linuxAbi,
    ElfImage&            info) noexcept {
    using namespace Abi;

    if (size < 64 || ReadField(image, 4) != 0x464c457f || image[4] != 2 || image[5] != 1 ||
        image[6] != 1 || ReadField(image + 16, 2) != 2 || ReadField(image + 18, 2) != 183 ||
        ReadField(image + 20, 4) != 1 || ReadField(image + 52, 2) != 64) {
        return -kExecFormat;
    }

    const uintptr_t start  = ReadField(image + 24, 8);
    const size_t    offset = ReadField(image + 32, 8);
    const size_t    stride = ReadField(image + 54, 2);
    const size_t    count  = ReadField(image + 56, 2);
    Segment         plan[8];
    if (offset > size || stride != 56 || count > (size - offset) / stride || count > 8) {
        return -kExecFormat;
    }

    size_t    loaded          = 0;
    bool      executableEntry = false;
    uintptr_t phdr            = 0;
    uintptr_t base            = 0;
    for (size_t index = 0; index < count; ++index) {
        const unsigned char* header = image + offset + index * stride;
        const uint64_t       type   = ReadField(header, 4);
        if (type == 2 || type == 3) {
            return -kExecFormat;
        }
        if (type != 1) {
            continue;
        }

        const uint64_t  flags      = ReadField(header + 4, 4);
        const size_t    fileOffset = ReadField(header + 8, 8);
        const uintptr_t address    = ReadField(header + 16, 8);
        const size_t    fileSize   = ReadField(header + 32, 8);
        const size_t    memorySize = ReadField(header + 40, 8);
        if (fileOffset > size || fileSize > size - fileOffset || fileSize > memorySize) {
            return -kExecFormat;
        }
        if (memorySize == 0) {
            continue;
        }
        // Keep all load segments inside the image prefix of one board-safe aperture.
        const uintptr_t candidate  = address & ~(kUserAperture - 1);
        const size_t    imageBytes = linuxAbi ? kCompatImageBytes : kImageEnd - kUserBase;
        const uintptr_t relative   = address - candidate;
        if (!SupportsBase(candidate, linuxAbi) || (loaded != 0 && candidate != base) || flags < 4 ||
            flags > 6 || relative >= imageBytes || address % kUserPage != fileOffset % kUserPage ||
            memorySize > imageBytes - relative) {
            return -kExecFormat;
        }
        base = candidate;

        const MemoryAccess access =
            flags == 5 ? MemoryAccess::EXECUTE
                       : (flags == 6 ? MemoryAccess::READ_WRITE : MemoryAccess::READ_ONLY);
        const size_t  displacement = address % kUserPage;
        const Segment segment{
            address,
            address - displacement,
            (displacement + memorySize + kUserPage - 1) / kUserPage,
            fileOffset,
            fileSize,
            access};
        if (offset >= fileOffset && offset - fileOffset <= fileSize &&
            count * stride <= fileSize - (offset - fileOffset)) {
            phdr = address + offset - fileOffset;
        }
        for (size_t earlier = 0; earlier < loaded; ++earlier) {
            if (Overlaps(plan[earlier], segment)) {
                return -kExecFormat;
            }
        }
        plan[loaded++] = segment;
        executableEntry |=
            access == MemoryAccess::EXECUTE && start >= address && start - address < memorySize;
    }

    if (!executableEntry || start % 4 != 0) {
        return -kExecFormat;
    }
    space.Initialize(base);
    for (size_t index = 0; index < loaded; ++index) {
        const Segment& segment = plan[index];
        if (!space.Map(segment.base_, segment.pages_, segment.access_) ||
            !space.Write(segment.address_, image + segment.offset_, segment.bytes_, true)) {
            space.Reset();
            return -kNoMemory;
        }
    }
    info = {start, phdr, count};
    return 0;
}

}  // namespace XOS::MiniOS::Detail
