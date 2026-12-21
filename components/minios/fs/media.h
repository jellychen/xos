/**
 * @file media.h
 * @brief Shared sector-backed file descriptions for raw removable volumes.
 */

#ifndef MINIOS_FS_MEDIA_H
#define MINIOS_FS_MEDIA_H

#include "abi/file.h"
#include "fs/media-entry.h"
#include "abi/syscall.h"
#include "process/descriptor.h"

#include <stddef.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Shared cursor retained by duplicate and inherited descriptors.
 */
struct MediaFile : OpenDescription {
    /**
     * @brief Disk identity and immutable allocation boundary.
     */
    MediaEntry entry_;

    /**
     * @brief Shared byte position, independent of positioned operations.
     */
    int64_t offset_;
};

/**
 * @brief Reads a little-endian halfword even on unaligned big-endian hosts.
 * @param bytes First accessible byte.
 * @return Decoded value.
 */
[[nodiscard]] inline uint16_t Media16(const uint8_t* bytes) noexcept {
    return bytes[0] | (unsigned{bytes[1]} << 8);
}

/**
 * @brief Reads a little-endian word without typed aliasing.
 * @param bytes First accessible byte.
 * @return Decoded value.
 */
[[nodiscard]] inline uint32_t Media32(const uint8_t* bytes) noexcept {
    return Media16(bytes) | (uint32_t{Media16(bytes + 2)} << 16);
}

/**
 * @brief Returns a borrowed sector buffer valid until the next sector access.
 * @param sector Zero-based disk sector.
 * @return Sector bytes or null on invalid addressing or failed I/O.
 */
[[nodiscard]] const uint8_t* MediaSector(uint32_t sector) noexcept;

/**
 * @brief Resolves an exFAT directory record and checks the entry set checksum.
 */
[[nodiscard]] int FindExFatFile(const char* path, MediaEntry& entry) noexcept;

/**
 * @brief Maps a sector from a contiguous allocation or a cluster chain.
 */
[[nodiscard]] bool ExFatSector(const MediaEntry& entry, uint32_t index, uint32_t& sector) noexcept;

/**
 * @brief Resolves a FAT12, FAT16 or FAT32 directory path from a validated boot sector.
 */
[[nodiscard]] int FindFatFile(const char* path, MediaEntry& entry) noexcept;

/**
 * @brief Resolves an extent-backed file from the ext4 root inode.
 */
[[nodiscard]] int FindExtFile(const char* path, MediaEntry& entry) noexcept;

/**
 * @brief Resolves an allocated FAT12, FAT16 or FAT32 file sector.
 */
[[nodiscard]] bool FatSector(uint32_t first, uint32_t index, uint32_t& sector) noexcept;

/**
 * @brief Maps a logical ext4 sector, returning zero for an unwritten hole.
 */
[[nodiscard]] bool ExtSector(uint32_t inode, uint32_t index, uint32_t& sector) noexcept;

/**
 * @brief Returns the attached disk length in 512-byte sectors.
 */
[[nodiscard]] uint32_t MediaCapacity() noexcept;

/**
 * @brief Checks a raw volume signature before enabling the native snapshot writer.
 */
[[nodiscard]] bool DetectMedia() noexcept;

/**
 * @brief Checks for an absolute path through the removable volume.
 */
[[nodiscard]] bool MediaPath(const char* path) noexcept;

/**
 * @brief Resolves a verified media path without allocating an open description.
 * @param path Absolute pathname accepted by MediaPath.
 * @param entry Resolved disk entry on success.
 * @return Zero or a negative lookup error.
 */
[[nodiscard]] int LookupMedia(const char* path, MediaEntry& entry) noexcept;

/**
 * @brief Builds matching pathname and open-descriptor attributes for a disk entry.
 * @param entry Resolved file or directory.
 * @return Native metadata without host addresses.
 */
[[nodiscard]] Abi::FileInfo MediaInfo(const MediaEntry& entry) noexcept;

/**
 * @brief Opens an existing regular file without modifying allocation metadata.
 */
[[nodiscard]] int OpenMedia(const char* path, unsigned flags, MediaFile*& file) noexcept;

/**
 * @brief Updates the cursor or synchronizes pending device writes.
 */
[[nodiscard]] intptr_t
ControlMedia(MediaFile& file, Abi::Syscall call, intptr_t displacement, uintptr_t origin) noexcept;

/**
 * @brief Transfers one sector fragment with read-modify-write for partial updates.
 */
[[nodiscard]] int MediaFragment(
    const MediaEntry& entry,
    uint32_t          offset,
    void*             bytes,
    unsigned          count,
    bool              writing) noexcept;

/**
 * @brief Copies user data a sector at a time, preserving partial progress on error.
 * @param file Open disk object.
 * @param call Read, write or a positioned variant.
 * @param length Requested byte count.
 * @param position Explicit offset for positioned operations.
 * @param copy Checked user copy, true direction copies into the kernel.
 * @return Bytes transferred or negative errno before any progress.
 */
[[nodiscard]] intptr_t TransferMedia(
    MediaFile&   file,
    Abi::Syscall call,
    size_t       length,
    int64_t      position,
    auto         copy) noexcept {
    using namespace Abi;
    const bool writing    = call == Syscall::WRITE || call == Syscall::PWRITE;
    const bool positioned = call == Syscall::PREAD || call == Syscall::PWRITE;
    const auto access     = file.status_ & kAccessMask;
    if (access == (writing ? kReadOnly : kWriteOnly)) {
        return -kBadDescriptor;
    }

    const auto start = positioned ? position : file.offset_;
    if (start < 0) {
        return -kInvalid;
    }
    if (!length) {
        return 0;
    }
    if (writing && !positioned && (file.status_ & kAppend)) {
        return -kNoSpace;
    }
    if (start >= file.entry_.size_) {
        return writing ? -kNoSpace : 0;
    }

    const uint32_t available = file.entry_.size_ - start;
    if (length > available) {
        if (writing) {
            return -kNoSpace;
        }
        length = available;
    }
    if (length > INTPTR_MAX) {
        return -kOverflow;
    }

    uint8_t  buffer[512];
    intptr_t done = 0;
    while (static_cast<size_t>(done) < length) {
        const uint32_t offset = start + done;
        const unsigned tail   = 512 - offset % 512;
        const unsigned count  = length - done < tail ? length - done : tail;
        if (writing && !copy(done, buffer, count, true)) {
            return done ? done : -kFault;
        }
        if (const int error = MediaFragment(file.entry_, offset, buffer, count, writing)) {
            return done ? done : error;
        }
        if (!writing && !copy(done, buffer, count, false)) {
            return done ? done : -kFault;
        }
        done += count;
        if (!positioned) {
            file.offset_ += count;
        }
    }
    return done;
}

}  // namespace XOS::MiniOS::Detail

#endif
