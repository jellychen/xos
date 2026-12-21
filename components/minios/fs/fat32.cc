/**
 * @file fat32.cc
 * @brief FAT12, FAT16 and FAT32 cluster chains and VFAT directory name resolution.
 */

#include "fs/media.h"

namespace XOS::MiniOS::Detail {

namespace {

using namespace Abi;

/*
 * Legacy volumes have a fixed root between the tables and cluster two.
 * The scheduler serializes access to one attached volume.
 */
constinit unsigned g_width    = 0;
constinit uint32_t g_root     = 0;
constinit uint32_t g_reserved = 0;
constinit uint32_t g_table    = 0;
constinit uint32_t g_data     = 0;
constinit uint32_t g_limit    = 0;
constinit unsigned g_shift    = 0;

/**
 * @brief Tests a data cluster against the BPB-derived data area.
 * @param cluster Cluster number without the reserved high nibble.
 * @return True for a physical allocation unit.
 */
bool ValidCluster(uint32_t cluster) noexcept {
    return cluster >= 2 && cluster < g_limit && cluster < g_reserved;
}

/**
 * @brief Reads one masked chain link from the selected allocation table.
 * @param cluster Current data cluster.
 * @return Next cluster, end marker or zero on failure.
 */
uint32_t Next(uint32_t cluster) noexcept {
#if MINIOS_MODULE_fat12
    if (g_width == 12) {
        const unsigned offset = cluster + (cluster >> 1);
        const auto*    bytes  = MediaSector(g_table + (offset >> 9));
        if (!bytes) {
            return 0;
        }

        /*
         * Packed 12-bit entries can straddle sectors. Save the low byte
         * before the single sector cache is replaced.
         */
        const unsigned index = offset & 511;
        const unsigned low   = bytes[index];
        if (index == 511) {
            bytes = MediaSector(g_table + (offset >> 9) + 1);
            if (!bytes) {
                return 0;
            }
        }
        const unsigned pair = low | (unsigned{bytes[(index + 1) & 511]} << 8);
        return cluster & 1 ? pair >> 4 : pair & 0xfff;
    }
#endif
#if MINIOS_MODULE_fat16
    if (g_width == 16) {
        const auto* bytes = MediaSector(g_table + cluster / 256);
        return bytes ? Media16(bytes + cluster % 256 * 2) : 0;
    }
#endif
#if MINIOS_MODULE_fat32
    const auto* bytes = MediaSector(g_table + cluster / 128);
    return bytes ? Media32(bytes + cluster % 128 * 4) & 0x0fffffff : 0;
#else
    return 0;
#endif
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
    uint32_t   cluster   = entry.id_;
    const bool fixed     = !cluster && g_width != 32;
    unsigned   remaining = 0;
    unsigned   checksum  = 0;
    bool       matches   = false;
    for (unsigned visited = 0; visited < g_limit - 2 && visited < (32768u >> g_shift); ++visited) {
        if (!fixed && !ValidCluster(cluster)) {
            return -kIo;
        }
        const uint32_t first = fixed ? g_root : g_data + ((cluster - 2) << g_shift);
        const uint32_t pages = fixed ? g_data - g_root : 1u << g_shift;
        for (unsigned page = 0; page < pages; ++page) {
            const auto* bytes = MediaSector(first + page);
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
                const uint32_t high = g_width == 32 ? Media16(record + 20) & 0xfff : 0;
                const uint32_t id   = (high << 16) | Media16(record + 26);
                entry = {id, Media32(record + 28), (record[11] & 16) != 0, !(record[11] & 1)};
                return ValidCluster(id) || (!id && !entry.directory_ && !entry.size_) ? 0 : -kIo;
            }
        }
        if (fixed) {
            return -kNoEntry;
        }
        cluster = Next(cluster);
        if (cluster >= g_reserved + 8) {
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
    if (!boot || !boot[13] || (boot[13] & (boot[13] - 1))) {
        return -kIo;
    }

    /*
     * Infer width from the data cluster count. OEM strings and labels are
     * descriptive only. Check the BPB and table capacity before following links.
     */
    const unsigned tables   = boot[16];
    const unsigned reserved = Media16(boot + 14);
    const unsigned roots    = Media16(boot + 17);
    const bool     legacy   = roots != 0;
    const unsigned active   = !legacy && (boot[40] & 128) ? boot[40] & 15 : 0;
    const uint32_t sectors  = Media16(boot + 19) ? Media16(boot + 19) : Media32(boot + 32);
    const uint32_t size     = legacy ? Media16(boot + 22) : Media32(boot + 36);
    const uint64_t root     = reserved + uint64_t{tables} * size;
    const uint64_t start    = root + roots / 16;
    if (!reserved || !size || active >= tables || roots % 16 || start >= sectors ||
        sectors > MediaCapacity() || (!legacy && (Media16(boot + 42) || Media16(boot + 19)))) {
        return -kIo;
    }
    const unsigned shift = __builtin_ctz(boot[13]);
    const uint32_t count = (sectors - start) >> shift;
    const unsigned width = count < 4085 ? 12 : count < 65525 ? 16 : 32;
    if (!count || legacy != (width != 32) || count > 0x0fffffee ||
        uint64_t{count + 2} * width > uint64_t{size} * 4096) {
        return -kIo;
    }
    switch (width) {
#if MINIOS_MODULE_fat12
    case 12: g_reserved = 0xff0; break;
#endif
#if MINIOS_MODULE_fat16
    case 16: g_reserved = 0xfff0; break;
#endif
#if MINIOS_MODULE_fat32
    case 32: g_reserved = 0x0ffffff0; break;
#endif
    default: return -kUnsupported;
    }
    g_width = width;
    g_shift = shift;
    g_limit = count + 2;
    g_root  = root;
    g_table = reserved + active * size;
    g_data  = start;
    entry   = {legacy ? 0u : Media32(boot + 44), 0, true, false};
    if (!legacy && !ValidCluster(entry.id_)) {
        return -kIo;
    }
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
