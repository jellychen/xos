/**
 * @file fat32.cc
 * @brief FAT32 cluster chains and VFAT directory name resolution.
 */

#include "fs/media.h"

namespace XOS::MiniOS::Detail {

namespace {

using namespace Abi;

constinit uint32_t g_table = 0;
constinit uint32_t g_data  = 0;
constinit uint32_t g_limit = 0;
constinit unsigned g_shift = 0;

/**
 * @brief Tests a data cluster against the BPB-derived data area.
 * @param cluster Cluster number without the reserved high nibble.
 * @return True for a physical allocation unit.
 */
bool ValidCluster(uint32_t cluster) noexcept {
    return cluster >= 2 && cluster < g_limit;
}

/**
 * @brief Reads one masked chain link from the selected allocation table.
 * @param cluster Current data cluster.
 * @return Next cluster, end marker or zero on failure.
 */
uint32_t Next(uint32_t cluster) noexcept {
    const auto* bytes = MediaSector(g_table + cluster / 128);
    return bytes ? Media32(bytes + cluster % 128 * 4) & 0x0fffffff : 0;
}

/**
 * @brief Compares Latin letters without altering punctuation or encoded bytes.
 * @param left Directory character.
 * @param right Input character.
 * @return True when equal ignoring ASCII case.
 */
bool Equal(unsigned left, unsigned right) noexcept {
    const auto fold = [](unsigned c) { return c >= 'a' && c <= 'z' ? c - 32 : c; };
    return fold(left) == fold(right);
}

/**
 * @brief Checks an unpadded base name and optional extension.
 * @param record Short directory entry.
 * @param name Requested component.
 * @param length Requested component length.
 * @return True when the short alias matches.
 */
bool ShortName(const uint8_t* record, const char* name, unsigned length) noexcept {
    unsigned pos = 0;
    for (unsigned i = 0; i < 11; ++i) {
        if (record[i] == ' ') {
            continue;
        }
        if (i == 8 && (pos >= length || name[pos++] != '.')) {
            return false;
        }
        if (pos >= length || !Equal(record[i], static_cast<uint8_t>(name[pos++]))) {
            return false;
        }
    }
    return pos == length;
}

/**
 * @brief Searches a bounded directory chain, verifying ordered long name fragments.
 * @param entry Directory on entry and resolved child on success.
 * @param name Requested component.
 * @param length Component bytes.
 * @return Zero or negative errno.
 */
int Lookup(MediaEntry& entry, const char* name, unsigned length) noexcept {
    if (!entry.directory_) {
        return -kNotDirectory;
    }
    uint32_t cluster   = entry.id_;
    unsigned remaining = 0;
    unsigned checksum  = 0;
    bool     matches   = false;
    for (unsigned visited = 0; visited < g_limit - 2 && visited < (32768u >> g_shift); ++visited) {
        if (!ValidCluster(cluster)) {
            return -kIo;
        }
        for (unsigned page = 0; page < (1u << g_shift); ++page) {
            const auto* bytes = MediaSector(g_data + ((cluster - 2) << g_shift) + page);
            if (!bytes) {
                return -kIo;
            }
            for (unsigned offset = 0; offset < 512; offset += 32) {
                const auto* record = bytes + offset;
                if (!record[0]) {
                    return -kNoEntry;
                }
                if (record[0] == 0xe5) {
                    matches = false;
                    continue;
                }
                if (record[11] == 15) {
                    const unsigned ordinal = record[0] & 0x3f;
                    if (record[0] & 0x40) {
                        matches   = ordinal == (length + 12) / 13;
                        remaining = ordinal;
                        checksum  = record[13];
                    }
                    if (!remaining || remaining != ordinal || checksum != record[13]) {
                        matches = false;
                        continue;
                    }
                    const unsigned     start      = --remaining * 13;
                    constexpr unsigned kOffsets[] = {1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30};
                    for (unsigned j = 0; matches && j < 13; ++j) {
                        const unsigned pos   = start + j;
                        const unsigned value = Media16(record + kOffsets[j]);
                        matches = pos < length ? Equal(value, static_cast<uint8_t>(name[pos]))
                                               : value == (pos == length ? 0 : 0xffff);
                    }
                    continue;
                }

                uint8_t sum = 0;
                for (unsigned j = 0; j < 11; ++j) {
                    sum = ((sum >> 1) | (sum << 7)) + record[j];
                }
                const bool named = matches && !remaining && sum == checksum;
                matches          = false;
                if ((record[11] & 8) || (!named && !ShortName(record, name, length))) {
                    continue;
                }
                const uint32_t id = (uint32_t{Media16(record + 20)} << 16) | Media16(record + 26);
                entry = {id, Media32(record + 28), (record[11] & 16) != 0, !(record[11] & 1)};
                return ValidCluster(id) || (!id && !entry.directory_ && !entry.size_) ? 0 : -kIo;
            }
        }
        cluster = Next(cluster);
        if (cluster >= 0x0ffffff8) {
            return -kNoEntry;
        }
    }
    return -kIo;
}

}  // namespace

/**
 * @brief Locates a logical sector through a bounded FAT chain.
 * @param first Starting cluster.
 * @param index Relative sector.
 * @param sector Destination physical sector.
 * @return True on a mapped allocation.
 */
bool FatSector(uint32_t first, uint32_t index, uint32_t& sector) noexcept {
    const unsigned steps = index >> g_shift;
    if (steps >= g_limit - 2 || !ValidCluster(first)) {
        return false;
    }
    for (unsigned i = 0; i < steps; ++i) {
        first = Next(first);
        if (!ValidCluster(first)) {
            return false;
        }
    }
    sector = g_data + ((first - 2) << g_shift) + (index & ((1u << g_shift) - 1));
    return true;
}

/**
 * @brief Checks the BPB and resolves a path through nested FAT32 directories.
 * @param path Components beneath the disk root.
 * @param entry Resolved directory record.
 * @return Zero or negative errno.
 */
int FindFatFile(const char* path, MediaEntry& entry) noexcept {
    const auto* boot = MediaSector(0);
    if (!boot || !boot[13] || (boot[13] & (boot[13] - 1)) || Media16(boot + 42)) {
        return -kIo;
    }
    const unsigned tables   = boot[16];
    const unsigned reserved = Media16(boot + 14);
    const unsigned active   = boot[40] & 128 ? boot[40] & 15 : 0;
    const uint32_t sectors  = Media32(boot + 32);
    const uint32_t size     = Media32(boot + 36);
    const uint64_t start    = reserved + uint64_t{tables} * size;
    if (!reserved || active >= tables || start >= sectors || sectors > MediaCapacity()) {
        return -kIo;
    }
    const unsigned shift = __builtin_ctz(boot[13]);
    const uint32_t count = (sectors - start) >> shift;
    if (count < 65525 || count > 0x0fffffee || count + 2 > uint64_t{size} * 128) {
        return -kIo;
    }
    g_shift = shift;
    g_limit = count + 2;
    g_table = reserved + active * size;
    g_data  = start;
    entry   = {Media32(boot + 44), 0, true, false};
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
