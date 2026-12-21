/**
 * @file media.cc
 * @brief Serialized raw volume I/O with one bounded sector cache.
 */

#include "fs/media.h"

#include "kernel/frame-allocator.h"
#include "drivers/media-device.h"

namespace XOS::MiniOS::Detail {

namespace {

using namespace Abi;

alignas(512) constinit uint8_t g_bytes[512]{};
constinit uint32_t                    g_cached = UINT32_MAX;
constinit KernelObjectPool<MediaFile> g_handles;

enum class Format {
    NONE,
    FAT,
    EXFAT,
    EXT
};

constinit Format g_format = Format::NONE;

/**
 * @brief Releases the cursor when the final descriptor closes.
 * @param file Shared open description.
 */
void ReleaseMedia(OpenDescription& file) noexcept {
    g_handles.Destroy(static_cast<MediaFile&>(file));
}

}  // namespace

/**
 * @brief Returns a borrowed sector buffer valid until the next sector access.
 * @param sector Zero-based disk sector.
 * @return Sector bytes or null on invalid addressing or failed I/O.
 */
const uint8_t* MediaSector(uint32_t sector) noexcept {
    if (sector >= MediaCapacity()) {
        return nullptr;
    }
    if (sector != g_cached) {
        g_cached = UINT32_MAX;
        if (!MediaDeviceIo(sector, g_bytes, false)) {
            return nullptr;
        }
        g_cached = sector;
    }
    return g_bytes;
}

/**
 * @brief Checks a raw volume signature before enabling the native snapshot writer.
 */
bool DetectMedia() noexcept {
    if (g_format != Format::NONE) {
        return true;
    }
    if (!MediaCapacity()) {
        return false;
    }
    const auto* boot = MediaSector(0);
    if (boot && Media32(boot + 3) == 0x41465845 && Media32(boot + 7) == 0x20202054) {
        g_format = Format::EXFAT;
        return true;
    }
    if (boot && Media16(boot + 510) == 0xaa55 && Media16(boot + 11) == 512 &&
        ((Media16(boot + 17) && Media16(boot + 22)) ||
         (!Media16(boot + 17) && !Media16(boot + 22) && Media32(boot + 36)))) {
        g_format = Format::FAT;
        return true;
    }
    const auto* super = MediaSector(2);
    if (super && Media16(super + 56) == 0xef53) {
        g_format = Format::EXT;
        return true;
    }
    g_cached = UINT32_MAX;
    return false;
}

/**
 * @brief Checks for an absolute path through the removable volume.
 */
bool MediaPath(const char* path) noexcept {
    for (const char* prefix = "/media/"; *prefix; ++prefix) {
        if (*path++ != *prefix) {
            return false;
        }
    }
    return DetectMedia();
}

int LookupMedia(const char* path, MediaEntry& entry) noexcept {
    int result = -kUnsupported;
#if MINIOS_MODULE_exfat
    if (g_format == Format::EXFAT) {
        result = FindExFatFile(path + 7, entry);
    }
#endif
#if MINIOS_MODULE_fat12 || MINIOS_MODULE_fat16 || MINIOS_MODULE_fat32
    if (g_format == Format::FAT) {
        result = FindFatFile(path + 7, entry);
    }
#endif
#if MINIOS_MODULE_ext4 || MINIOS_MODULE_ext2
    if (g_format == Format::EXT) {
        result = FindExtFile(path + 7, entry);
    }
#endif
    return result;
}

Abi::FileInfo MediaInfo(const MediaEntry& entry) noexcept {
    Abi::FileInfo info{};
    info.device_ = 0x100;
    info.inode_  = entry.id_;
    info.mode_ =
        entry.directory_ ? kModeDirectory | 0555 : kModeRegular | (entry.writable_ ? 0666 : 0444);
    info.size_       = entry.size_;
    info.links_      = entry.directory_ ? 2 : 1;
    info.block_size_ = 512;
    info.blocks_     = (uint64_t{entry.size_} + 511) / 512;
    return info;
}

/**
 * @brief Opens an existing regular file without modifying allocation metadata.
 */
int OpenMedia(const char* path, unsigned flags, MediaFile*& file) noexcept {
    const unsigned access = flags & kAccessMask;
    if (access == kAccessMask || (flags & ~(kAccessMask | kOpenCloseOnExec | kOpenCloseOnFork |
                                            kMutableStatus | kOpenNoFollow | kOpenNoCtty))) {
        return -kUnsupported;
    }
    MediaEntry entry{};
    const int  result = LookupMedia(path, entry);
    if (result) {
        return result;
    }
    if (entry.directory_) {
        return -kIsDirectory;
    }
    if (!entry.writable_ && access != kReadOnly) {
        return -kReadOnlyFs;
    }

    file = g_handles.Create();
    if (!file) {
        return -kNoMemory;
    }
    file->entry_   = entry;
    file->kind_    = DescriptorKind::MEDIA;
    file->release_ = ReleaseMedia;
    file->status_  = flags & (kAccessMask | kMutableStatus);
    return 0;
}

/**
 * @brief Updates the cursor or synchronizes pending device writes.
 */
intptr_t
ControlMedia(MediaFile& file, Syscall call, intptr_t displacement, uintptr_t origin) noexcept {
    if (call == Syscall::FSYNC) {
        return FlushMediaDevice() ? 0 : -kIo;
    }
    if (call != Syscall::LSEEK || origin > 2) {
        return -kInvalid;
    }
    const int64_t base = origin == 0 ? 0 : origin == 1 ? file.offset_ : file.entry_.size_;
    int64_t       next;
    if (__builtin_add_overflow(base, displacement, &next) || next < 0) {
        return -kInvalid;
    }
    if (next > INTPTR_MAX) {
        return -kOverflow;
    }
    file.offset_ = next;
    return next;
}

/**
 * @brief Transfers one sector fragment with read-modify-write for partial updates.
 */
int MediaFragment(
    const MediaEntry& entry,
    uint32_t          offset,
    void*             bytes,
    unsigned          count,
    bool              writing) noexcept {
    uint32_t       sector = 0;
    const unsigned start  = offset % 512;
    if (count > 512 - start || offset >= entry.size_ || count > entry.size_ - offset) {
        return -kInvalid;
    }
#if MINIOS_MODULE_exfat
    if (g_format == Format::EXFAT && !ExFatSector(entry, offset / 512, sector)) {
        return -kIo;
    }
#endif
#if MINIOS_MODULE_fat12 || MINIOS_MODULE_fat16 || MINIOS_MODULE_fat32
    if (g_format == Format::FAT && !FatSector(entry.id_, offset / 512, sector)) {
        return -kIo;
    }
#endif
#if MINIOS_MODULE_ext4 || MINIOS_MODULE_ext2
    if (g_format == Format::EXT && !ExtSector(entry.id_, offset / 512, sector)) {
        return -kIo;
    }
#endif
    if (!sector) {
        if (writing) {
            return -kNoSpace;
        }
        __builtin_memset(bytes, 0, count);
        return 0;
    }
    if (!MediaSector(sector)) {
        return -kIo;
    }
    if (writing) {
        if (!entry.writable_) {
            return -kReadOnlyFs;
        }
        __builtin_memcpy(g_bytes + start, bytes, count);
        if (!MediaDeviceIo(sector, g_bytes, true)) {
            g_cached = UINT32_MAX;
            return -kIo;
        }
    } else {
        __builtin_memcpy(bytes, g_bytes + start, count);
    }
    return 0;
}

}  // namespace XOS::MiniOS::Detail
