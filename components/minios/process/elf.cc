/**
 * @file elf.cc
 * @brief Validated loading of static ELF64 program segments for AArch64.
 */

#include "process/elf.h"

#include "abi/syscall.h"
#include "process/elf-reader.h"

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
 * @param compatAbi True for compatibility ELF startup.
 * @return True for a supported base that cannot overlap board hardware.
 */
bool SupportsBase(uintptr_t base, bool compatAbi) noexcept {
    if (!compatAbi) {
        return base == kUserBase;
    }

    return base == kLargeImageBase || base == kCompatUserBase ||
           (base >= kCompatLowFirst && base < kCompatLowEnd);
}

}  // namespace

/**
 * @brief Validates all load records before mapping, then copies each initialized image extent.
 * @param space Empty destination address space.
 * @param image Borrowed ELF file.
 * @param size Number of readable file bytes.
 * @param compatAbi True for a compatibility executable.
 * @param info Output metadata for process startup.
 * @return Zero, ENOEXEC for bad format, or ENOMEM for unavailable frames.
 */
int LoadElf(
    AddressSpace&        space,
    const unsigned char* image,
    size_t               size,
    bool                 compatAbi,
    ElfImage&            info) noexcept {
    using namespace Abi;

    ElfReader elf{};
    Segment   plan[8];
    if (!elf.Open(image, size, 183, true, true) || elf.count_ > 64) {
        return -kExecFormat;
    }

    const uintptr_t start  = elf.entry_;
    const size_t    offset = elf.table_offset_;
    const size_t    stride = elf.stride_;
    const size_t    count  = elf.count_;

    size_t    imageExtent     = 0;
    size_t    loaded          = 0;
    bool      executableEntry = false;
    uintptr_t phdr            = 0;
    uintptr_t base            = 0;
    for (size_t index = 0; index < count; ++index) {
        ElfSegment header{};
        if (!elf.Read(index, header) || header.type_ == 2 || header.type_ == 3) {
            return -kExecFormat;
        }
        if (header.type_ != 1) {
            continue;
        }

        const uint32_t  flags      = header.flags_;
        const size_t    fileOffset = header.offset_;
        const uintptr_t address    = header.address_;
        const size_t    fileSize   = header.bytes_;
        const size_t    memorySize = header.memory_;
        if (memorySize == 0) {
            continue;
        }

        /*
         * Keep all load segments inside the image prefix of one board-safe aperture.
         */
        const bool large = compatAbi && address >= kLargeImageBase && address < kExtendedMapEnd;
        const uintptr_t candidate = large ? kLargeImageBase : address & ~(kUserAperture - 1);
        const size_t imageBytes   = large ? kExtendedMapEnd - kLargeImageBase : kMapEnd - kUserBase;
        const uintptr_t relative  = address - candidate;
        if (!SupportsBase(candidate, compatAbi) || (loaded != 0 && candidate != base) ||
            flags < 4 || flags > 6 || relative >= imageBytes ||
            address % kUserPage != fileOffset % kUserPage || memorySize > imageBytes - relative) {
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

        /*
         * TLS, RELRO and unwind metadata do not consume entries in the load plan.
         */
        if (loaded == sizeof(plan) / sizeof(plan[0])) {
            return -kExecFormat;
        }

        const size_t end = segment.base_ - base + segment.pages_ * kUserPage;
        if (end > imageExtent) {
            imageExtent = end;
        }
        plan[loaded++] = segment;
        executableEntry |=
            access == MemoryAccess::EXECUTE && start >= address && start - address < memorySize;
    }

    if (!executableEntry || start % 4 != 0) {
        return -kExecFormat;
    }
    if (base == kLargeImageBase) {
        space.Initialize(kCompatUserBase, 0);
    } else {
        space.Initialize(base, imageExtent);
    }
    for (size_t index = 0; index < loaded; ++index) {
        const Segment& segment = plan[index];

        /*
         * The partial last file page must be private while loading the payload.
         * Entirely zero-filled pages can share one frame until their first write.
         */
        const size_t initialized =
            segment.bytes_
                ? (segment.address_ - segment.base_ + segment.bytes_ + kUserPage - 1) / kUserPage
                : 0;
        const size_t     zeros = segment.pages_ - initialized;
        const ImageRange payload{
            image + segment.offset_, segment.bytes_, segment.address_ - segment.base_};
        if ((initialized && !space.Map(
                                segment.base_,
                                initialized,
                                segment.access_,
                                0,
                                AddressSpace::Mapping::PRIVATE,
                                false,
                                &payload)) ||
            (zeros && !space.Map(
                          segment.base_ + initialized * kUserPage,
                          zeros,
                          segment.access_,
                          0,
                          AddressSpace::Mapping::DEFERRED))) {
            space.Reset();
            return -kNoMemory;
        }
    }
    info = {start, phdr, count};
    return 0;
}

}  // namespace XOS::MiniOS::Detail
