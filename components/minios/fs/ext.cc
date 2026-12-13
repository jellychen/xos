/**
 * @file ext.cc
 * @brief Shared ext2 and ext4 geometry, inode lookup and directory traversal.
 */

#include "fs/media.h"
#include "fs/ext.h"

namespace XOS::MiniOS::Detail {

namespace {

using namespace Abi;

/*
 * The device is fixed for the boot. Publish geometry only after checking the
 * superblock and rejecting volumes requiring journal replay.
 */
constinit bool     g_extents         = false;
constinit uint32_t g_blocks          = 0;
constinit uint32_t g_sectors         = 0;
constinit uint32_t g_inodes          = 0;
constinit uint32_t g_perGroup        = 0;
constinit unsigned g_inodeBytes      = 0;
constinit unsigned g_descriptorBytes = 0;
constinit bool     g_writable        = false;

/**
 * @brief Checks geometry and features needed for safe block addressing.
 * @return True for supported, clean volumes.
 */
bool Geometry() noexcept {
    const auto* super = MediaSector(2);
    if (!super || Media16(super + 56) != 0xef53 || Media16(super + 58) != 1 ||
        Media32(super + 24) > 2) {
        return false;
    }

    /*
     * FILETYPE, EXTENTS, 64BIT, FLEX_BG and CSUM_SEED do not require replay.
     * Reject unknown incompatible features and bigalloc cluster addressing.
     */
    const uint32_t features   = Media32(super + 96);
    const uint32_t compatible = Media32(super + 100);
    const bool     extents    = (features & 0x40) != 0;
#if !MINIOS_MODULE_ext4
    if (extents) {
        return false;
    }
#endif
#if !MINIOS_MODULE_ext2
    if (!extents) {
        return false;
    }
#endif
    if ((features & ~0x22c2u) || (compatible & 0x200) ||
        (!extents && ((features & ~2u) || (Media32(super + 92) & 4)))) {
        return false;
    }

    const unsigned sectors    = 2u << Media32(super + 24);
    const unsigned descriptor = features & 0x80 ? Media16(super + 254) : 32;
    const unsigned bytes      = Media16(super + 88);
    const uint32_t blocks     = Media32(super + 4);
    if (!blocks || uint64_t{blocks} * sectors > MediaCapacity() || !Media32(super + 40) ||
        Media32(super + 20) != unsigned(sectors == 2) ||
        (features & 0x80 && (descriptor != 64 || Media32(super + 336))) || bytes < 128 ||
        bytes > sectors * 512 || (bytes & (bytes - 1))) {
        return false;
    }
    g_extents         = extents;
    g_blocks          = blocks;
    g_sectors         = sectors;
    g_inodes          = Media32(super);
    g_perGroup        = Media32(super + 40);
    g_inodeBytes      = bytes;
    g_descriptorBytes = descriptor;
    g_writable        = !(compatible & ~0x47fu);
    return true;
}

/**
 * @brief Reads the fixed inode prefix through its block group descriptor.
 * @param id One-based inode number.
 * @return Borrowed prefix or null for a malformed or unsupported inode.
 */
const uint8_t* InodeBytes(uint32_t id) noexcept {
    if (!id || id > g_inodes || !g_perGroup) {
        return nullptr;
    }
    uint32_t group = 0;
    uint32_t local = id - 1;
    if (local >= g_perGroup) {
        /*
         * ARMv6 has no hardware divide or runtime helper. The divisor may be
         * non-power-of-two even on otherwise conventional filesystems.
         */
        for (int bit = 31; bit >= 0; --bit) {
            if ((local >> bit) >= g_perGroup) {
                local -= g_perGroup << bit;
                group |= 1u << bit;
            }
        }
    }
    const unsigned shift = g_descriptorBytes == 64 ? 3 : 4;
    const auto*    bytes = MediaSector((g_sectors == 2 ? 4 : g_sectors) + (group >> shift));
    if (!bytes) {
        return nullptr;
    }

    const auto*    descriptor = bytes + (group & ((1u << shift) - 1)) * g_descriptorBytes;
    const uint32_t table      = Media32(descriptor + 8);
    const uint64_t offset     = uint64_t{local} * g_inodeBytes;
    const uint64_t sector     = uint64_t{table} * g_sectors + (offset >> 9);
    if (!table || sector >= g_blocks * g_sectors ||
        (g_descriptorBytes == 64 && Media32(descriptor + 40))) {
        return nullptr;
    }
    bytes = MediaSector(sector);
    if (!bytes) {
        return nullptr;
    }
    const auto* inode = bytes + (offset & 511);
    const auto  flags = Media32(inode + 32);
    return ((flags & 0x80000) != 0) == g_extents && !(flags & 0x10100800) && Media16(inode + 26) &&
                   !Media32(inode + 108)
               ? inode
               : nullptr;
}

/**
 * @brief Matches a single directory component, skipping deleted and checksum records.
 * @param entry Parent on entry and resolved child on success.
 * @param name Requested component.
 * @param length Exact component length.
 * @return Zero or a negative file error.
 */
int Lookup(MediaEntry& entry, const char* name, unsigned length) noexcept {
    if (!entry.directory_) {
        return -kNotDirectory;
    }
    if (entry.size_ > 16 * 1024 * 1024) {
        return -kUnsupported;
    }

    uint32_t sector   = 0;
    uint32_t previous = UINT32_MAX;
    for (uint32_t offset = 0; offset < entry.size_;) {
        if (previous != offset / 512) {
            previous = offset / 512;
            if (!ExtSector(entry.id_, previous, sector) || !sector) {
                return -kIo;
            }
        }
        const auto*    data = MediaSector(sector);
        const unsigned at   = offset % 512;
        if (!data || entry.size_ - offset < 8) {
            return -kIo;
        }
        uint8_t     prefix[8];
        const auto* record = data + at;
        if (at > 504) {
            if ((offset & (g_sectors * 512 - 1)) + 8 > g_sectors * 512) {
                return -kIo;
            }
            __builtin_memcpy(prefix, record, 4);
            const auto* next = MediaSector(sector + 1);
            if (!next) {
                return -kIo;
            }
            __builtin_memcpy(prefix + 4, next, 4);
            record = prefix;
        }
        const uint32_t child = Media32(record);
        const unsigned size  = Media16(record + 4);
        const unsigned block = g_sectors * 512;
        if (size < 8u + record[6] || size % 4 || size > block - (offset & (block - 1)) ||
            size > entry.size_ - offset) {
            return -kIo;
        }

        if (child && length == record[6]) {
            unsigned i = 0;
            for (; i < length; ++i) {
                const auto  index = at + 8 + i;
                const auto* part  = MediaSector(sector + index / 512);
                if (!part) {
                    return -kIo;
                }
                if (part[index % 512] != static_cast<uint8_t>(name[i])) {
                    break;
                }
            }
            if (i == length) {
                const auto* inode = InodeBytes(child);
                if (!inode) {
                    return -kUnsupported;
                }
                const unsigned mode = Media16(inode);
                const auto     type = mode & 0xf000;
                if (type != 0x4000 && type != 0x8000) {
                    return -kUnsupported;
                }
                entry = {
                    child,
                    Media32(inode + 4),
                    type == 0x4000,
                    g_writable && (mode & 0222) && !(Media32(inode + 32) & 0x100070)};
                return 0;
            }
        }
        offset += size;
    }
    return -kNoEntry;
}

}  // namespace

/**
 * @brief Selects the inode block mapping defined by the superblock.
 * @param inode Source inode number.
 * @param index Logical sector relative to the file.
 * @param sector Physical sector or zero for a sparse range.
 * @return False on corrupt extents or device failure.
 */
bool ExtSector(uint32_t inode, uint32_t index, uint32_t& sector) noexcept {
    const auto* bytes = InodeBytes(inode);
    if (!bytes) {
        return false;
    }
#if MINIOS_MODULE_ext4
    if (g_extents) {
        return ExtentSector(bytes, index, g_sectors, g_blocks, sector);
    }
#endif
#if MINIOS_MODULE_ext2
    return IndirectSector(bytes, index, g_sectors, g_blocks, sector);
#else
    return false;
#endif
}

/**
 * @brief Resolves absolute media components starting at inode two.
 * @param path Relative path beneath the media root.
 * @param entry Final media record.
 * @return Zero or negative errno.
 */
int FindExtFile(const char* path, MediaEntry& entry) noexcept {
    if (!Geometry()) {
        return -kUnsupported;
    }
    const auto* root = InodeBytes(2);
    if (!root || (Media16(root) & 0xf000) != 0x4000) {
        return -kIo;
    }
    entry = {2, Media32(root + 4), true, false};
    while (*path) {
        const char* name = path;
        while (*path && *path != '/') {
            ++path;
        }
        if (const int error = Lookup(entry, name, path - name)) {
            return error;
        }
        if (*path && !entry.directory_) {
            return -kNotDirectory;
        }
        while (*path == '/') {
            ++path;
        }
    }
    return 0;
}

}  // namespace XOS::MiniOS::Detail
