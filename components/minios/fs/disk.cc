/**
 * @file disk.cc
 * @brief Crash-tolerant filesystem snapshots and migration from version-one volumes.
 */

#include "fs/disk.h"

#include "drivers/virtio-block.h"
#include "fs/checksum.h"
#include "fs/legacy-node.h"
#include "kernel/text.h"

#include <stddef.h>

namespace XOS::MiniOS::Detail {

namespace {

/*
 * Version two starts beyond both original slots so migration can preserve them.
 */
constexpr unsigned kLegacyRecordSectors = sizeof(LegacyInode) / kSectorBytes;
constexpr unsigned kLegacySlotSectors   = 1 + kLegacyInodeCount * kLegacyRecordSectors;
constexpr unsigned kModernBase          = 2 * kLegacySlotSectors;
constexpr unsigned kTableSectors        = kInodeCount * sizeof(Inode) / kSectorBytes;
constexpr unsigned kModernSlotSectors   = 1 + kTableSectors + kStorageBytes / kSectorBytes;
constexpr unsigned kWriteChunk          = 2 * kFileBlock;
constexpr uint64_t kLegacyMagic         = 0x3153464f494e494dull;
constexpr uint64_t kModernMagic         = 0x3253464f494e494dull;

static_assert(kTableSectors * kSectorBytes == kInodeCount * sizeof(Inode));
static_assert(kStorageBytes % kSectorBytes == 0);
static_assert(kWriteChunk % kSectorBytes == 0);

/**
 * @brief Result of looking up committed snapshots in one disk region.
 */
enum class MountResult {
    /**
     * @brief The newest recoverable payload has been staged.
     */
    MOUNTED,

    /**
     * @brief Both commit sectors are unused.
     */
    BLANK,

    /**
     * @brief Recognized headers with no recoverable payload.
     */
    DAMAGED,

    /**
     * @brief A read failed or a foreign commit sector is present.
     */
    UNKNOWN,
};

/**
 * @brief Commit record written to the first sector of either snapshot format.
 */
struct alignas(kSectorBytes) Commit {
    /**
     * @brief Disk format and version identifier.
     */
    uint64_t magic_;

    /**
     * @brief Nonzero generation number.
     */
    uint64_t revision_;

    /**
     * @brief CRC-32 of the inode records and file bytes.
     */
    uint32_t checksum_;

    /**
     * @brief CRC-32 of the preceding fields.
     */
    uint32_t header_crc_;

    /**
     * @brief Unused bytes kept zero on disk.
     */
    uint8_t padding_[kSectorBytes - 24];
};

static_assert(sizeof(Commit) == kSectorBytes);
static_assert(offsetof(Commit, header_crc_) == 20);

/*
 * Selected format and active slot. Only the table and a bounded DMA buffer need staging.
 */
constinit uint64_t g_revision     = 0;
constinit unsigned g_slot         = 0;
constinit bool     g_writable     = false;
constinit bool     g_attached     = false;
constinit bool     g_modern       = true;
constinit bool     g_packedCommit = false;

/*
 * A bit stays set until that particular slot has a durable commit header.
 * Mounts start cold because the inactive generation may have a different layout.
 */
static_assert(kStorageBytes == 64 * kFileBlock);
constinit uint64_t g_dirtyBlocks[2]{UINT64_MAX, UINT64_MAX};

alignas(kSectorBytes) constinit Inode g_staging[kInodeCount]{};
alignas(kSectorBytes) constinit uint8_t g_write_chunk[kWriteChunk]{};
constinit LegacyInode g_legacy{};

/**
 * @brief Finds the first sector of an independently committed snapshot.
 * @param modern True for version two.
 * @param slot Slot number, zero or one.
 * @return Header sector on the disk.
 */
unsigned SlotSector(bool modern, unsigned slot) noexcept {
    return modern ? kModernBase + slot * kModernSlotSectors : slot * kLegacySlotSectors;
}

/**
 * @brief Rounds a payload transfer up to the next full sector.
 * @param length Logical payload length in bytes.
 * @return Sector count, or zero for an empty payload.
 */
unsigned SectorsFor(unsigned length) noexcept {
    return (length + kSectorBytes - 1) / kSectorBytes;
}

/**
 * @brief Copies a span between non-overlapping staging or live buffers.
 * @param output Destination bytes.
 * @param input Source bytes.
 * @param length Number of bytes to copy.
 */
void CopyBytes(uint8_t* output, const uint8_t* input, unsigned length) noexcept {
    for (unsigned index = 0; index < length; ++index) {
        output[index] = input[index];
    }
}

/**
 * @brief Checks that a stored basename is terminated and has no separators.
 * @param name Fixed-width disk basename field.
 * @return True for legal non-reserved names.
 */
bool ValidName(const char* name) noexcept {
    for (unsigned index = 0; index < kNameBytes; ++index) {
        if (name[index] == '\0') {
            return index != 0 && !MatchesText(name, ".") && !MatchesText(name, "..");
        }
        if (name[index] == '/') {
            return false;
        }
    }
    return false;
}

/**
 * @brief Rejects malformed entries, cyclic parent chains and duplicate names.
 * @param limit Number of inode slots in the snapshot format.
 * @param data Arena holding the staged file data.
 * @return True for a structurally valid staged snapshot.
 */
bool ValidateNodes(unsigned limit, const FileArena& data) noexcept {
    if (g_staging[0].kind_ != kDirectory || g_staging[0].linked_ != 1 ||
        g_staging[0].parent_ != 0 || g_staging[0].size_ != 0 || g_staging[0].reserved_ != 0) {
        return false;
    }
    for (unsigned index = 1; index < limit; ++index) {
        const Inode& node = g_staging[index];
        if (node.kind_ == 0) {
            if (node.linked_ != 0 || node.size_ != 0) {
                return false;
            }
            continue;
        }
        if ((node.kind_ != kDirectory && node.kind_ != kRegular && node.kind_ != kSymbolicLink &&
             node.kind_ != kSocketNode) ||
            node.linked_ != 1 || node.reserved_ != 0 ||
            ((node.kind_ == kDirectory || node.kind_ == kSocketNode) && node.size_ != 0) ||
            node.parent_ >= limit || !ValidName(node.name_)) {
            return false;
        }

        if (node.kind_ == kSymbolicLink) {
            if (node.size_ == 0 || node.size_ >= kLinkBytes) {
                return false;
            }
            for (unsigned byte = 0; byte < node.size_; ++byte) {
                if (data[node.data_offset_ + byte] == 0) {
                    return false;
                }
            }
        }

        unsigned parent = node.parent_;
        for (unsigned depth = 0; parent != 0; ++depth) {
            if (parent >= limit || depth == limit || g_staging[parent].kind_ != kDirectory ||
                g_staging[parent].linked_ != 1) {
                return false;
            }
            parent = g_staging[parent].parent_;
        }
        for (unsigned earlier = 1; earlier < index; ++earlier) {
            const Inode& peer = g_staging[earlier];
            if (peer.linked_ && peer.parent_ == node.parent_ &&
                MatchesText(peer.name_, node.name_)) {
                return false;
            }
        }
    }
    return true;
}

/**
 * @brief Reads the version-two inode table and the occupied sectors of its packed payload.
 * @param sector First sector after the commit header.
 * @param data Boot-time destination for the staged data.
 * @param used Output length of the staged file data.
 * @param checksum Expected CRC-32 of the table and file data.
 * @return True when the payload is intact and safe to import.
 */
bool ReadModern(unsigned sector, FileArena& data, unsigned& used, uint32_t checksum) noexcept {
    if (!TransferBlocks(sector, g_staging, kTableSectors, false)) {
        return false;
    }
    used = 0;
    for (const Inode& node : g_staging) {
        const unsigned expected = node.size_ == 0 ? 0 : used;
        if (node.data_offset_ != expected || node.size_ > kStorageBytes - used) {
            return false;
        }
        used += node.size_;
    }
    if (used != 0 && !TransferBlocks(sector + kTableSectors, data, SectorsFor(used), false)) {
        return false;
    }

    return Checksum(data, used, Checksum(g_staging, sizeof(g_staging))) == checksum &&
           ValidateNodes(kInodeCount, data);
}

/**
 * @brief Converts the original fixed-size records into the packed staging arena.
 * @param sector First sector after the commit header.
 * @param data Boot-time destination for the staged data.
 * @param used Output length of the staged file data.
 * @param checksum Expected CRC-32 of the original records.
 * @return True when the complete version-one snapshot is valid.
 */
bool ReadLegacy(unsigned sector, FileArena& data, unsigned& used, uint32_t checksum) noexcept {
    for (Inode& node : g_staging) {
        node = {};
    }
    used         = 0;
    uint32_t crc = 0;
    for (unsigned index = 0; index < kLegacyInodeCount; ++index) {
        if (!TransferBlocks(sector, &g_legacy, kLegacyRecordSectors, false)) {
            return false;
        }
        sector += kLegacyRecordSectors;
        crc          = Checksum(&g_legacy, sizeof(g_legacy), crc);
        Inode& node  = g_staging[index];
        node.kind_   = g_legacy.kind_;
        node.linked_ = g_legacy.linked_;
        if (node.kind_ == 0) {
            continue;
        }

        const unsigned length = g_legacy.size_;
        if (length > kLegacyFileBytes ||
            (node.kind_ == kSymbolicLink &&
             (length >= kLinkBytes || g_legacy.content_[length] != 0))) {
            return false;
        }

        node.size_        = length;
        node.data_offset_ = length == 0 ? 0 : used;
        node.parent_      = g_legacy.parent_;
        node.mode_        = g_legacy.mode_;
        for (unsigned byte = 0; byte < kNameBytes; ++byte) {
            node.name_[byte] = g_legacy.name_[byte];
        }
        CopyBytes(data + used, g_legacy.content_, length);
        used += length;
    }
    return crc == checksum && ValidateNodes(kLegacyInodeCount, data);
}

/**
 * @brief Validates a commit header before trusting its generation or payload CRC.
 * @param header Header read from one slot.
 * @param magic Disk format for this region.
 * @return True for a recognized, intact commit record.
 */
bool ValidCommit(const Commit& header, uint64_t magic) noexcept {
    return header.magic_ == magic && header.revision_ != 0 &&
           Checksum(&header, offsetof(Commit, header_crc_)) == header.header_crc_;
}

/**
 * @brief Checks for an unused commit sector before allowing implicit formatting.
 * @param header Header read from a snapshot slot.
 * @return True when the whole sector is zeroed.
 */
bool BlankCommit(const Commit& header) noexcept {
    const auto* bytes = reinterpret_cast<const uint8_t*>(&header);
    for (unsigned index = 0; index < kSectorBytes; ++index) {
        if (bytes[index] != 0) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Stages the newest intact generation of one disk format.
 * @param modern True for version two.
 * @param data Boot-time destination for staged file data.
 * @param used Output length of the selected file payload.
 * @return Whether this region mounted, is blank, or failed validation.
 */
MountResult MountFormat(bool modern, FileArena& data, unsigned& used) noexcept {
    Commit         headers[2]{};
    const bool     read0  = TransferBlocks(SlotSector(modern, 0), &headers[0], 1, false);
    const bool     read1  = TransferBlocks(SlotSector(modern, 1), &headers[1], 1, false);
    const uint64_t magic  = modern ? kModernMagic : kLegacyMagic;
    const bool     empty0 = read0 && BlankCommit(headers[0]);
    const bool     empty1 = read1 && BlankCommit(headers[1]);
    if (empty0 && empty1) {
        return MountResult::BLANK;
    }

    const bool     valid0 = read0 && ValidCommit(headers[0], magic);
    const bool     valid1 = read1 && ValidCommit(headers[1], magic);
    const unsigned first =
        valid1 && (!valid0 || headers[1].revision_ > headers[0].revision_) ? 1 : 0;
    for (unsigned attempt = 0; attempt < 2; ++attempt) {
        const unsigned slot   = first ^ attempt;
        const Commit&  header = headers[slot];
        if (!(slot == 0 ? valid0 : valid1)) {
            continue;
        }

        const unsigned sector = SlotSector(modern, slot) + 1;
        if (modern ? ReadModern(sector, data, used, header.checksum_)
                   : ReadLegacy(sector, data, used, header.checksum_)) {
            g_revision = header.revision_;
            g_slot     = slot;
            return MountResult::MOUNTED;
        }
    }
    const bool known = read0 && read1 && (empty0 || headers[0].magic_ == magic) &&
                       (empty1 || headers[1].magic_ == magic);
    return known ? MountResult::DAMAGED : MountResult::UNKNOWN;
}

/**
 * @brief Builds a version-two table with payload offsets in inode order.
 * @param nodes Current inode table.
 */
void StageNodes(const Inode (&nodes)[kInodeCount]) noexcept {
    unsigned used = 0;
    for (unsigned index = 0; index < kInodeCount; ++index) {
        const Inode& source = nodes[index];
        Inode&       target = g_staging[index];
        if (!source.linked_ || source.reserved_) {
            target = {};
            continue;
        }
        target = source;
        if (source.size_ != 0) {
            target.data_offset_ = used;
            used += source.size_;
        }
    }
}

/**
 * @brief Submits just the stale halves of a two-page staging buffer.
 */
bool WriteChunk(unsigned sector, unsigned bytes, uint64_t dirty) noexcept {
    unsigned count = SectorsFor(bytes);
    if (!count) {
        return true;
    }

    constexpr unsigned sectorsPerPage = kFileBlock / kSectorBytes;
    unsigned           start          = 0;
    if (!(dirty & 1)) {
        if (!(dirty & 2) || count <= sectorsPerPage) {
            return true;
        }
        start = sectorsPerPage;
    } else if (!(dirty & 2) && count > sectorsPerPage) {
        count = sectorsPerPage;
    }
    return TransferBlocks(
        sector + start, g_write_chunk + start * kSectorBytes, count - start, true);
}

/**
 * @brief Streams the linked files in packed order using a bounded DMA buffer.
 * @param sector First sector after the commit header.
 * @param nodes Current inode table.
 * @param data Current file arena.
 * @param checksum Output CRC-32 of the snapshot.
 * @return True after all required writes were submitted successfully.
 */
bool WriteModern(
    unsigned sector,
    const Inode (&nodes)[kInodeCount],
    const FileArena& data,
    uint32_t&        checksum) noexcept {
    StageNodes(nodes);
    checksum = Checksum(g_staging, sizeof(g_staging));
    if (!TransferBlocks(sector, g_staging, kTableSectors, true)) {
        return false;
    }
    sector += kTableSectors;

    uint64_t dirty    = g_dirtyBlocks[g_slot ^ 1];
    unsigned buffered = 0;
    for (const Inode& node : nodes) {
        if (!node.linked_ || node.reserved_) {
            continue;
        }
        for (unsigned copied = 0; copied < node.size_;) {
            const unsigned remaining = node.size_ - copied;
            const unsigned room      = kWriteChunk - buffered;
            const unsigned count     = remaining < room ? remaining : room;
            CopyBytes(g_write_chunk + buffered, data + node.data_offset_ + copied, count);
            copied += count;
            buffered += count;
            if (buffered == kWriteChunk) {
                checksum = Checksum(g_write_chunk, buffered, checksum);
                if (!WriteChunk(sector, buffered, dirty)) {
                    return false;
                }
                dirty >>= 2;
                sector += kWriteChunk / kSectorBytes;
                buffered = 0;
            }
        }
    }

    const unsigned sectors = SectorsFor(buffered);
    for (unsigned index = buffered; index < sectors * kSectorBytes; ++index) {
        g_write_chunk[index] = 0;
    }
    checksum = Checksum(g_write_chunk, buffered, checksum);
    return WriteChunk(sector, buffered, dirty);
}

/**
 * @brief Writes a compatible snapshot to a volume too small for version two.
 * @param sector First sector after the commit header.
 * @param nodes Current inode table.
 * @param data Current file arena.
 * @param checksum Output CRC-32 of the fixed-size records.
 * @return True after all records were written successfully.
 */
bool WriteLegacy(
    unsigned sector,
    const Inode (&nodes)[kInodeCount],
    const FileArena& data,
    uint32_t&        checksum) noexcept {
    checksum = 0;
    for (unsigned index = 0; index < kLegacyInodeCount; ++index) {
        const Inode& node = nodes[index];
        g_legacy          = {};
        if (node.linked_ && !node.reserved_) {
            g_legacy.size_   = node.size_;
            g_legacy.parent_ = node.parent_;
            g_legacy.mode_   = node.mode_;
            g_legacy.kind_   = node.kind_;
            g_legacy.linked_ = node.linked_;
            for (unsigned byte = 0; byte < kNameBytes; ++byte) {
                g_legacy.name_[byte] = node.name_[byte];
            }
            CopyBytes(g_legacy.content_, data + node.data_offset_, node.size_);
        }
        checksum = Checksum(&g_legacy, sizeof(g_legacy), checksum);
        if (!TransferBlocks(sector, &g_legacy, kLegacyRecordSectors, true)) {
            return false;
        }
        sector += kLegacyRecordSectors;
    }
    return true;
}

}  // namespace

/**
 * @brief Selects a durable generation and imports it into the live filesystem.
 * @param nodes Destination inode table initially holding an empty root.
 * @param data Destination arena for the file payloads.
 * @return Occupied arena bytes, or zero when there is no recoverable snapshot.
 */
unsigned MountSnapshot(Inode (&nodes)[kInodeCount], FileArena& data) noexcept {
    InvalidateSnapshotLayout();
    g_slot                  = 0;
    g_revision              = 0;
    g_packedCommit          = false;
    g_writable              = false;
    const uint64_t capacity = GetBlockCapacity();
    g_attached              = capacity != 0;
    g_modern                = !g_attached || capacity >= kModernBase + 2 * kModernSlotSectors;
    if (capacity < kModernBase) {
        return 0;
    }

    unsigned          used   = 0;
    const MountResult modern = g_modern ? MountFormat(true, data, used) : MountResult::UNKNOWN;
    g_packedCommit           = modern == MountResult::MOUNTED;
    if (modern != MountResult::MOUNTED) {
        const MountResult legacy = MountFormat(false, data, used);

        /*
         * A recognized legacy snapshot can be imported without touching either old slot.
         * A foreign modern region stays untouched, even when the old pair still mounts.
         */
        const bool canUpgrade = modern == MountResult::BLANK || modern == MountResult::DAMAGED;
        if (legacy != MountResult::MOUNTED) {
            g_writable =
                legacy == MountResult::BLANK && (!g_modern || modern == MountResult::BLANK);
            return 0;
        }
        g_modern = canUpgrade;
    }
    g_writable = true;
    for (unsigned index = 0; index < kInodeCount; ++index) {
        nodes[index] = g_staging[index];
    }
    return used;
}

bool HasSnapshotDisk() noexcept {
    return g_attached;
}

/**
 * @brief Returns the writable inode count for the mounted format.
 * @return Inode count including the root inode.
 */
unsigned SnapshotInodeLimit() noexcept {
    return g_modern ? kInodeCount : kLegacyInodeCount;
}

/**
 * @brief Returns the maximum file size for the mounted format.
 * @return File size ceiling in bytes.
 */
unsigned SnapshotFileLimit() noexcept {
    return g_modern ? kStorageBytes : kLegacyFileBytes;
}

void InvalidateSnapshotLayout() noexcept {
    g_dirtyBlocks[0] = UINT64_MAX;
    g_dirtyBlocks[1] = UINT64_MAX;
}

void MarkSnapshotWrite(
    const Inode (&nodes)[kInodeCount],
    unsigned inode,
    unsigned offset,
    unsigned size) noexcept {
    if (!g_attached || !g_modern || !size || !nodes[inode].linked_ || nodes[inode].reserved_) {
        return;
    }

    /*
     * The snapshot omits unlinked files and packs the remaining bytes in
     * inode order, independently of their location in the in-memory arena.
     */
    for (unsigned i = 0; i < inode; ++i) {
        if (nodes[i].linked_ && !nodes[i].reserved_) {
            offset += nodes[i].size_;
        }
    }
    const unsigned first = offset / kFileBlock;
    const unsigned last  = (offset + size - 1) / kFileBlock;
    const uint64_t mask  = (UINT64_MAX << first) & (UINT64_MAX >> (63 - last));
    g_dirtyBlocks[0] |= mask;
    g_dirtyBlocks[1] |= mask;
}

/**
 * @brief Flushes the inactive snapshot before publishing its commit record.
 * @param nodes Current inode table.
 * @param data Current file arena.
 * @return True when durable, or when running in RAM-only mode.
 */
static bool WriteSnapshot(const Inode (&nodes)[kInodeCount], const FileArena& data) noexcept {
    if (!g_attached) {
        return true;
    }
    if (!g_writable || g_revision == UINT64_MAX) {
        return false;
    }

    const unsigned slot   = g_slot ^ 1;
    const unsigned sector = SlotSector(g_modern, slot);
    Commit         header{};
    if (!TransferBlocks(sector, &header, 1, true) || !FlushBlockDevice()) {
        return false;
    }

    const bool written = g_modern ? WriteModern(sector + 1, nodes, data, header.checksum_)
                                  : WriteLegacy(sector + 1, nodes, data, header.checksum_);
    if (!written || !FlushBlockDevice()) {
        return false;
    }

    header.magic_      = g_modern ? kModernMagic : kLegacyMagic;
    header.revision_   = g_revision + 1;
    header.header_crc_ = Checksum(&header, offsetof(Commit, header_crc_));
    if (!TransferBlocks(sector, &header, 1, true) || !FlushBlockDevice()) {
        return false;
    }
    g_dirtyBlocks[slot] = 0;
    g_packedCommit      = g_modern;
    g_revision          = header.revision_;
    g_slot              = slot;
    return true;
}

bool CommitSnapshot(const Inode (&nodes)[kInodeCount], const FileArena& data) noexcept {
    /*
     * Retry the entire inactive slot once. A persistent error preserves the
     * previous generation and both dirty masks for a later explicit sync.
     */
    return WriteSnapshot(nodes, data) || WriteSnapshot(nodes, data);
}

/**
 * @brief Locates a committed range without issuing a device request.
 * @param nodes Clean inode table.
 * @param inode Validated linked regular file.
 * @param offset Byte offset within that file.
 * @param length File bytes requested.
 * @param first Output starting sector.
 * @param sectors Output transfer count.
 * @param capacity Available bytes including sector padding.
 * @return Displacement to the first requested byte, or -1 on failure.
 */
int LocateSnapshotWindow(
    const Inode (&nodes)[kInodeCount],
    unsigned  inode,
    unsigned  offset,
    unsigned  length,
    unsigned& first,
    unsigned& sectors,
    unsigned  capacity) noexcept {
    if (!g_packedCommit || inode >= kInodeCount || !nodes[inode].linked_ ||
        nodes[inode].reserved_ || offset > nodes[inode].size_ || !length ||
        length > nodes[inode].size_ - offset) {
        return -1;
    }
    for (unsigned i = 0; i < inode; ++i) {
        if (nodes[i].linked_ && !nodes[i].reserved_) {
            offset += nodes[i].size_;
        }
    }
    const unsigned start = offset % kSectorBytes;
    sectors              = SectorsFor(start + length);
    first                = SlotSector(true, g_slot) + 1 + kTableSectors + offset / kSectorBytes;
    return sectors > capacity / kSectorBytes ? -1 : static_cast<int>(start);
}

/**
 * @brief Reads aligned sectors of a committed packed file into reserved DMA memory.
 * @param nodes Clean inode table.
 * @param inode Validated linked regular file.
 * @param offset Byte offset within that file.
 * @param length File bytes requested.
 * @param storage Exclusive destination sector window.
 * @param capacity Available bytes including sector padding.
 * @return Displacement to the first requested byte, or -1 on failure.
 */
int ReadSnapshotWindow(
    const Inode (&nodes)[kInodeCount],
    unsigned inode,
    unsigned offset,
    unsigned length,
    uint8_t* storage,
    unsigned capacity) noexcept {
    unsigned  first;
    unsigned  sectors;
    const int start = LocateSnapshotWindow(nodes, inode, offset, length, first, sectors, capacity);
    if (start < 0 || !TransferBlocks(first, storage, sectors, false)) {
        return -1;
    }

    return static_cast<int>(start);
}

}  // namespace XOS::MiniOS::Detail
