/**
 * @file volume.cc
 * @brief Versioned volume records with local parent references and inline payloads.
 */

#include "fs/volume.h"

#include "abi/syscall.h"
#include "kernel/text.h"

namespace XOS::MiniOS::Detail {

namespace {

/**
 * @brief Little-endian MV01 marker followed by a payload checksum.
 */
constexpr uint32_t kMagic  = 0x3130564d;
constexpr unsigned kHeader = 8;

/**
 * @brief Computes a corruption check over all records, including file bytes.
 * @param bytes First record.
 * @param size Payload length.
 * @return FNV-1a checksum.
 */
uint32_t Checksum(const uint8_t* bytes, unsigned size) noexcept {
    uint32_t hash = 2166136261u;
    for (unsigned i = 0; i < size; ++i) {
        hash = (hash ^ bytes[i]) * 16777619u;
    }
    return hash;
}

/**
 * @brief Rejects path components and targets that cannot round-trip through the VFS.
 * @param node Decoded local record.
 * @param bytes Validated payload range.
 * @return True when metadata and file type are supported.
 */
bool Valid(const Inode& node, const uint8_t* bytes) noexcept {
    unsigned length = 0;
    while (length < kNameBytes && node.name_[length]) {
        if (node.name_[length++] == '/') {
            return false;
        }
    }
    if (!length || length == kNameBytes || MatchesText(node.name_, ".") ||
        MatchesText(node.name_, "..") || node.mode_ > 0777 || node.linked_ != 1 || node.reserved_ ||
        node.parent_ >= kInodeCount) {
        return false;
    }
    if (node.kind_ == kSymbolicLink) {
        if (!node.size_ || node.size_ >= kLinkBytes) {
            return false;
        }
        for (unsigned i = 0; i < node.size_; ++i) {
            if (!bytes[i]) {
                return false;
            }
        }
        return true;
    }

    return node.kind_ == kRegular || (node.kind_ == kDirectory && !node.size_);
}

}  // namespace

/**
 * @brief Counts linked volume records, excluding transient socket endpoints.
 * @param root Mounted directory.
 * @param nodes Shared inode table.
 * @return Required bytes.
 */
unsigned VolumeBytes(unsigned root, const Inode (&nodes)[kInodeCount]) noexcept {
    unsigned bytes = kHeader;
    for (const auto& node : nodes) {
        if (node.linked_ && node.reserved_ == root && node.kind_ != kSocketNode) {
            bytes += sizeof(Inode) + node.size_;
        }
    }
    return bytes;
}

/**
 * @brief Encodes directory references as local identifiers, never runtime byte offsets.
 * @param root Mounted directory.
 * @param nodes Shared inode table.
 * @param data File storage.
 * @param output Pre-sized separate backing extent.
 */
void EncodeVolume(
    unsigned root,
    const Inode (&nodes)[kInodeCount],
    const FileArena& data,
    uint8_t*         output) noexcept {
    unsigned cursor = kHeader;
    for (unsigned i = 1; i < kInodeCount; ++i) {
        Inode record = nodes[i];
        if (!record.linked_ || record.reserved_ != root || record.kind_ == kSocketNode) {
            continue;
        }

        record.reserved_    = 0;
        record.data_offset_ = i;
        if (record.parent_ == root) {
            record.parent_ = 0;
        }
        __builtin_memcpy(output + cursor, &record, sizeof(record));
        cursor += sizeof(record);
        __builtin_memcpy(output + cursor, data + nodes[i].data_offset_, record.size_);
        cursor += record.size_;
    }
    const uint32_t header[] = {kMagic, Checksum(output + kHeader, cursor - kHeader)};
    __builtin_memcpy(output, header, sizeof(header));
}

/**
 * @brief Checks the entire image and reserves a translation for every local ID.
 * @param root Covered directory.
 * @param source Backing file.
 * @param nodes Live VFS table.
 * @param limit Number of usable slots.
 * @param data Packed payload arena.
 * @param used First available byte.
 * @return Zero after publication or negative errno before publication.
 */
int DecodeVolume(
    unsigned root,
    unsigned source,
    Inode (&nodes)[kInodeCount],
    unsigned   limit,
    FileArena& data,
    unsigned&  used) noexcept {
    const auto size = nodes[source].size_;
    if (!size) {
        return 0;
    }

    const auto* input = data + nodes[source].data_offset_;
    uint32_t    header[2];
    if (size < kHeader) {
        return -Abi::kInvalid;
    }
    __builtin_memcpy(header, input, kHeader);
    if (header[0] != kMagic || header[1] != Checksum(input + kHeader, size - kHeader)) {
        return -Abi::kInvalid;
    }

    /*
     * Records may be unaligned and children may precede their parents. Keep
     * offsets on the kernel stack instead of copying a second inode table.
     */
    unsigned      offsets[kInodeCount]{};
    unsigned char slots[kInodeCount]{};
    slots[0]           = root;
    unsigned next      = 1;
    unsigned available = kStorageBytes - used;
    for (unsigned cursor = kHeader; cursor < size;) {
        Inode record;
        if (size - cursor < sizeof(record)) {
            return -Abi::kInvalid;
        }
        __builtin_memcpy(&record, input + cursor, sizeof(record));
        const unsigned id = record.data_offset_;
        if (!id || id >= kInodeCount || offsets[id] ||
            record.size_ > size - cursor - sizeof(record) ||
            !Valid(record, input + cursor + sizeof(record))) {
            return -Abi::kInvalid;
        }
        while (next < limit && nodes[next].kind_) {
            ++next;
        }
        if (next >= limit || record.size_ > available) {
            return -Abi::kNoSpace;
        }
        available -= record.size_;
        offsets[id] = cursor;
        slots[id]   = next++;
        cursor += sizeof(record) + record.size_;
    }

    for (unsigned id = 1; id < kInodeCount; ++id) {
        if (!offsets[id]) {
            continue;
        }
        Inode record;
        __builtin_memcpy(&record, input + offsets[id], sizeof(record));
        unsigned parent = record.parent_;
        for (unsigned depth = 0; parent; ++depth) {
            if (depth >= kInodeCount || !offsets[parent]) {
                return -Abi::kInvalid;
            }
            Inode ancestor;
            __builtin_memcpy(&ancestor, input + offsets[parent], sizeof(ancestor));
            if (ancestor.kind_ != kDirectory) {
                return -Abi::kInvalid;
            }
            parent = ancestor.parent_;
        }
        for (unsigned prior = 1; prior < id; ++prior) {
            if (offsets[prior]) {
                Inode peer;
                __builtin_memcpy(&peer, input + offsets[prior], sizeof(peer));
                if (peer.parent_ == record.parent_ && MatchesText(peer.name_, record.name_)) {
                    return -Abi::kInvalid;
                }
            }
        }
    }
    for (unsigned id = 1; id < kInodeCount; ++id) {
        if (offsets[id]) {
            auto& node = nodes[slots[id]];
            __builtin_memcpy(&node, input + offsets[id], sizeof(node));
            node.parent_      = slots[node.parent_];
            node.reserved_    = root;
            node.data_offset_ = node.size_ ? used : 0;
            __builtin_memcpy(data + used, input + offsets[id] + sizeof(node), node.size_);
            used += node.size_;
        }
    }
    return 0;
}

}  // namespace XOS::MiniOS::Detail
