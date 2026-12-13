/**
 * @file exfat.cc
 * @brief exFAT boot region, entry sets and stream allocation traversal.
 */

#include "fs/media.h"

namespace XOS::MiniOS::Detail {

namespace {

using namespace Abi;

constinit uint32_t g_table    = 0;
constinit uint32_t g_heap     = 0;
constinit uint32_t g_clusters = 0;
constinit unsigned g_shift    = 0;

/**
 * @brief Validates the main boot checksum, excluding mutable volume state.
 * @return True when the entire checksum sector matches.
 */
bool CheckBoot() noexcept {
    uint32_t sum = 0;
    for (unsigned i = 0; i < 12; ++i) {
        const auto* data = MediaSector(i);
        if (!data) {
            return false;
        }
        if (i == 11) {
            for (unsigned j = 0; j < 512; j += 4) {
                if (Media32(data + j) != sum) {
                    return false;
                }
            }
            return true;
        }
        for (unsigned j = 0; j < 512; ++j) {
            if (!i && (j == 106 || j == 107 || j == 112)) {
                continue;
            }
            sum = ((sum >> 1) | (sum << 31)) + data[j];
        }
    }
    return false;
}

/**
 * @brief Validates a cluster address against the declared heap length.
 * @param id One-based on-disk cluster identifier with two reserved entries.
 * @return True for mapped data clusters.
 */
bool Valid(uint32_t id) noexcept {
    return id >= 2 && id - 2 < g_clusters;
}

/**
 * @brief Checks one entry set across sector boundaries, including all name records.
 * @param entry Directory to search, replaced with its matching child.
 * @param name Component bytes.
 * @param length Requested length.
 * @return Zero or a negative lookup error.
 */
int Lookup(MediaEntry& entry, const char* name, unsigned length) noexcept {
    if (!entry.directory_) {
        return -kNotDirectory;
    }
    unsigned   left       = 0;
    unsigned   index      = 0;
    unsigned   characters = 0;
    uint16_t   checksum   = 0;
    uint16_t   expected   = 0;
    MediaEntry child{};
    bool       matched     = false;
    bool       initialized = false;
    for (unsigned page = 0; page < 32768 && page * 512 < entry.size_; ++page) {
        uint32_t sector;
        if (!ExFatSector(entry, page, sector)) {
            return -kIo;
        }
        if (!sector) {
            break;
        }
        const auto* data = MediaSector(sector);
        if (!data) {
            return -kIo;
        }
        for (unsigned i = 0; i < 512; i += 32) {
            const auto* record = data + i;
            if (!record[0]) {
                return left ? -kIo : -kNoEntry;
            }
            if (!left) {
                if (record[0] != 0x85) {
                    continue;
                }
                left = record[1];
                if (left < 2 || left > 18) {
                    return -kUnsupported;
                }
                expected         = Media16(record + 2);
                child.directory_ = record[4] & 16;
                child.writable_  = !(record[4] & 1);
                checksum         = 0;
                characters       = 0;
                index            = 0;
            } else {
                --left;
                if (index == 1) {
                    if (record[0] != 0xc0 || !record[3] || (record[3] + 14) / 15 != int(left)) {
                        return -kIo;
                    }
                    matched           = record[3] == length;
                    child.contiguous_ = record[1] & 2;
                    child.id_         = Media32(record + 20);
                    child.size_       = Media32(record + 24);
                    initialized       = !Media32(record + 28) && !Media32(record + 12) &&
                                        Media32(record + 8) == child.size_;
                } else {
                    if (record[0] != 0xc1) {
                        return -kUnsupported;
                    }
                    for (unsigned j = 0; j < 15 && matched && characters < length; ++j) {
                        const auto fold = [](unsigned value) {
                            return value >= 'a' && value <= 'z' ? value - 32 : value;
                        };
                        matched = fold(Media16(record + 2 + 2 * j)) ==
                                  fold(static_cast<uint8_t>(name[characters++]));
                    }
                }
            }
            for (unsigned j = 0; j < 32; ++j) {
                if (index || (j != 2 && j != 3)) {
                    checksum = ((checksum >> 1) | (checksum << 15)) + record[j];
                }
            }
            ++index;
            if (!left) {
                if (checksum != expected) {
                    return -kIo;
                }
                if (matched && characters == length) {
                    if (!initialized) {
                        return -kUnsupported;
                    }
                    if ((child.size_ && !Valid(child.id_)) || (child.directory_ && !child.size_)) {
                        return -kIo;
                    }
                    entry = child;
                    return 0;
                }
            }
        }
    }
    return left ? -kIo : -kNoEntry;
}

}  // namespace

/**
 * @brief Resolves contiguous data or follows checked allocation table links.
 * @param entry File or directory stream.
 * @param index Logical sector number.
 * @param sector Physical sector, zero for end of the root directory.
 * @return False for a malformed allocation.
 */
bool ExFatSector(const MediaEntry& entry, uint32_t index, uint32_t& sector) noexcept {
    const uint32_t steps   = index >> g_shift;
    uint32_t       cluster = entry.id_;
    if (!Valid(cluster) || steps >= g_clusters) {
        return false;
    }
    if (entry.contiguous_) {
        if (steps >= g_clusters - (cluster - 2)) {
            return false;
        }
        cluster += steps;
    } else {
        for (uint32_t i = 0; i < steps; ++i) {
            const auto* bytes = MediaSector(g_table + cluster / 128);
            if (!bytes) {
                return false;
            }
            cluster = Media32(bytes + cluster % 128 * 4);
            if (entry.directory_ && cluster == UINT32_MAX) {
                sector = 0;
                return true;
            }
            if (!Valid(cluster)) {
                return false;
            }
        }
    }
    sector = g_heap + ((cluster - 2) << g_shift) + (index & ((1u << g_shift) - 1));
    return true;
}

/**
 * @brief Validates single-table exFAT geometry and searches the requested path.
 * @param path Relative path beneath the media root.
 * @param entry Resolved object.
 * @return Zero or negative errno.
 */
int FindExFatFile(const char* path, MediaEntry& entry) noexcept {
    const auto* boot = MediaSector(0);
    if (!boot || Media16(boot + 510) != 0xaa55 || Media16(boot + 104) != 0x100 || boot[108] != 9 ||
        boot[109] > 16 || boot[110] != 1 || Media32(boot + 76) || (Media16(boot + 106) & 7)) {
        return -kUnsupported;
    }
    const uint32_t sectors = Media32(boot + 72);
    const uint32_t table   = Media32(boot + 80);
    const uint32_t size    = Media32(boot + 84);
    const uint32_t heap    = Media32(boot + 88);
    const uint32_t count   = Media32(boot + 92);
    const uint32_t root    = Media32(boot + 96);
    const unsigned shift   = boot[109];
    if (sectors > MediaCapacity() || table < 24 || uint64_t{table} + size > heap || !count ||
        uint64_t{count} + 2 > uint64_t{size} * 128 || heap + (uint64_t{count} << shift) > sectors ||
        !CheckBoot()) {
        return -kIo;
    }

    g_heap     = heap;
    g_table    = table;
    g_clusters = count;
    g_shift    = shift;
    entry      = {root, UINT32_MAX, true, false};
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
