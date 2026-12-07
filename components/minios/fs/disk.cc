/**
 * @file disk.cc
 * @brief Crash-tolerant two-slot filesystem commits with explicit VirtIO flushes.
 */

#include "fs/disk.h"

#include "drivers/virtio-block.h"
#include "kernel/text.h"

namespace XOS::MiniOS::Detail {
namespace {

// Each slot holds one commit sector followed by a complete copy of all linked inodes.
constexpr unsigned kDataSectors = kInodeCount * sizeof(Inode) / kSectorBytes;
constexpr unsigned kSlotSectors = kDataSectors + 1;
constexpr uint64_t kMagic       = 0x3153464f494e494dull;

/**
 * @brief Header encoded in the first sector of a snapshot slot.
 */
struct alignas(kSectorBytes) Commit {
    /**
     * @brief Disk format and version identifier.
     */
    uint64_t magic_;
    /**
     * @brief Nonzero commit sequence number.
     */
    uint64_t revision_;
    /**
     * @brief CRC-32 of the complete inode payload.
     */
    uint32_t checksum_;
    /**
     * @brief CRC-32 of the preceding header fields.
     */
    uint32_t header_crc_;
};

static_assert(sizeof(Commit) == kSectorBytes);

// Latest selected generation and staging buffer with no transient open inode state.
constinit uint64_t g_revision = 0;
constinit bool     g_writable = false;
constinit bool     g_attached = false;
constinit Inode    g_staging[kInodeCount]{};

/**
 * @brief Computes a CRC over the supplied bytes without lookup tables.
 * @param input Readable buffer.
 * @param length Number of bytes covered.
 * @return CRC-32 of the buffer.
 */
uint32_t Checksum(const void* input, unsigned length) noexcept {
    const auto* bytes = static_cast<const uint8_t*>(input);
    uint32_t    crc   = 0xffffffffu;
    for (unsigned index = 0; index < length; ++index) {
        crc ^= bytes[index];
        for (unsigned bit = 0; bit < 8; ++bit) {
            crc = crc >> 1 ^ (0xedb88320u & (0u - (crc & 1u)));
        }
    }
    return ~crc;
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
 * @brief Rejects unknown kinds, invalid lengths, cyclic parent chains and duplicate names.
 * @return True for a structurally valid inode snapshot.
 */
bool ValidateNodes() noexcept {
    if (g_staging[0].kind_ != kDirectory || g_staging[0].linked_ != 1 ||
        g_staging[0].parent_ != 0 || g_staging[0].size_ != 0) {
        return false;
    }
    for (unsigned index = 1; index < kInodeCount; ++index) {
        const Inode& node = g_staging[index];
        if (node.kind_ == 0) {
            if (node.linked_ != 0) {
                return false;
            }
            continue;
        }
        if ((node.kind_ != kDirectory && node.kind_ != kRegular) || node.linked_ != 1 ||
            node.size_ > kFileBytes || (node.kind_ == kDirectory && node.size_ != 0) ||
            node.parent_ >= kInodeCount || !ValidName(node.name_)) {
            return false;
        }

        unsigned parent = node.parent_;
        for (unsigned depth = 0; parent != 0; ++depth) {
            if (parent >= kInodeCount || depth == kInodeCount ||
                g_staging[parent].kind_ != kDirectory || g_staging[parent].linked_ != 1) {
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
 * @brief Validates a commit header before trusting its revision or payload checksum.
 * @param header Header read from one slot.
 * @return True for a recognized, intact commit record.
 */
bool ValidCommit(const Commit& header) noexcept {
    return header.magic_ == kMagic && header.revision_ != 0 &&
           Checksum(&header, 20) == header.header_crc_;
}

/**
 * @brief Loads one complete snapshot into staging and validates its contents.
 * @param slot Disk slot number, zero or one.
 * @param header Already-validated commit header.
 * @return True when staging contains the committed filesystem.
 */
bool ReadSlot(unsigned slot, const Commit& header) noexcept {
    return TransferBlocks(slot * kSlotSectors + 1, g_staging, kDataSectors, false) &&
           Checksum(g_staging, sizeof(g_staging)) == header.checksum_ && ValidateNodes();
}

}  // namespace

/**
 * @brief Selects the newest intact disk slot or keeps the caller's empty root.
 * @param nodes Destination filesystem inode array.
 */
void MountSnapshot(Inode (&nodes)[kInodeCount]) noexcept {
    const uint64_t capacity = GetBlockCapacity();
    g_attached              = capacity != 0;
    if (capacity < 2 * kSlotSectors) {
        return;
    }

    Commit headers[2]{};
    if (!TransferBlocks(0, &headers[0], 1, false) ||
        !TransferBlocks(kSlotSectors, &headers[1], 1, false)) {
        return;
    }
    const bool valid0 = ValidCommit(headers[0]);
    const bool valid1 = ValidCommit(headers[1]);
    if (!valid0 && !valid1) {
        // Only a blank image can be initialized implicitly. Preserve unknown disk formats.
        g_writable = headers[0].magic_ == 0 && headers[1].magic_ == 0;
        return;
    }

    const unsigned first =
        valid1 && (!valid0 || headers[1].revision_ > headers[0].revision_) ? 1 : 0;
    for (unsigned attempt = 0; attempt < 2; ++attempt) {
        const unsigned slot = first ^ attempt;
        if (ValidCommit(headers[slot]) && ReadSlot(slot, headers[slot])) {
            for (unsigned index = 0; index < kInodeCount; ++index) {
                nodes[index] = g_staging[index];
            }
            g_revision = headers[slot].revision_;
            g_writable = true;
            return;
        }
    }
}

/**
 * @brief Publishes a durable commit only after its independent payload has been flushed.
 * @param nodes Current inode table, including transient open unlinked entries.
 * @return True when the cache was committed, or when running in RAM-only mode.
 */
bool CommitSnapshot(const Inode (&nodes)[kInodeCount]) noexcept {
    if (!g_attached) {
        return true;
    }
    if (!g_writable || g_revision == UINT64_MAX) {
        return false;
    }

    for (unsigned index = 0; index < kInodeCount; ++index) {
        if (nodes[index].linked_ != 0) {
            g_staging[index] = nodes[index];
        } else {
            g_staging[index] = {};
        }
    }

    const uint64_t revision = g_revision + 1;
    const unsigned sector   = (revision % 2) * kSlotSectors;
    Commit         header{};
    if (!TransferBlocks(sector, &header, 1, true) || !FlushBlockDevice() ||
        !TransferBlocks(sector + 1, g_staging, kDataSectors, true) || !FlushBlockDevice()) {
        return false;
    }

    header.magic_      = kMagic;
    header.revision_   = revision;
    header.checksum_   = Checksum(g_staging, sizeof(g_staging));
    header.header_crc_ = Checksum(&header, 20);
    if (!TransferBlocks(sector, &header, 1, true) || !FlushBlockDevice()) {
        return false;
    }
    g_revision = revision;
    return true;
}

}  // namespace XOS::MiniOS::Detail
