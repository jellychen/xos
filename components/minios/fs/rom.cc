/**
 * @file rom.cc
 * @brief Parser for the independently packed MiniOS system image mounted at /bin.
 */

#include "fs/rom.h"

#include "fs/checksum.h"
#include "fs/node.h"
#include "kernel/text.h"

#include <stdint.h>

namespace XOS::MiniOS::Detail {

namespace {

/*
 * Version-one records contain a basename, file extent, startup selector and execute flag.
 */
constexpr char     kMagic[]      = "MINIOSR1";
constexpr size_t   kHeaderBytes  = 24;
constexpr size_t   kRecordBytes  = kNameBytes + 16;
constexpr unsigned kMaximumFiles = 128;
constexpr uint32_t kExecutable   = 1;
constexpr uint32_t kCompatAbi    = 2;

/*
 * Files borrow the immutable reservation and become visible only after all records validate.
 */
constinit RomFile  g_files[kMaximumFiles]{};
constinit unsigned g_file_count = 0;

/*
 * Zero is empty. Indices are stored plus one so files retain their on-disk directory order.
 */
constexpr unsigned kBuckets = kMaximumFiles * 2;
constinit uint16_t g_index[kBuckets]{};

/**
 * @brief Locates the exact basename or the first unused bucket in this immutable mount.
 */
unsigned Bucket(const char* name) noexcept {
    uint32_t hash = 2166136261u;
    for (const char* c = name; *c; ++c) {
        hash = (hash ^ static_cast<unsigned char>(*c)) * 16777619u;
    }
    unsigned slot = hash % kBuckets;
    while (g_index[slot] && !MatchesText(name, g_files[g_index[slot] - 1].name_)) {
        slot = (slot + 1) % kBuckets;
    }
    return slot;
}

/**
 * @brief Decodes a 32-bit little-endian field without an alignment requirement.
 * @param field First readable byte of the field.
 * @return Host integer value.
 */
uint32_t Read32(const unsigned char* field) noexcept {
    return static_cast<uint32_t>(field[0]) | static_cast<uint32_t>(field[1]) << 8 |
           static_cast<uint32_t>(field[2]) << 16 | static_cast<uint32_t>(field[3]) << 24;
}

/**
 * @brief Validates magic and fixed header fields before reading the image body.
 * @param image Boot image reservation.
 * @param capacity Readable length of the reservation.
 * @return True if the fixed header fits and its magic is recognized.
 */
bool HasHeader(const unsigned char* image, size_t capacity) noexcept {
    if (capacity < kHeaderBytes) {
        return false;
    }
    for (size_t index = 0; index < sizeof(kMagic) - 1; ++index) {
        if (image[index] != kMagic[index]) {
            return false;
        }
    }
    return Read32(image + 20) == 0;
}

/**
 * @brief Checks that a record contains a valid basename and no duplicate entries.
 * @param name Fixed-width name field within the checked record.
 * @return True when the file name can be exposed in /bin.
 */
bool IsValidName(const char* name) noexcept {
    size_t length = 0;
    while (length < kNameBytes && name[length] != '\0') {
        if (name[length++] == '/') {
            return false;
        }
    }
    if (length == 0 || length == kNameBytes || MatchesText(name, ".") || MatchesText(name, "..")) {
        return false;
    }

    return true;
}

}  // namespace

/**
 * @brief Computes the byte distance between the validated file boundaries.
 * @return Logical file size.
 */
size_t RomFile::Size() const noexcept {
    return reinterpret_cast<uintptr_t>(end_) - reinterpret_cast<uintptr_t>(bytes_);
}

/**
 * @brief Checks the initialized image layout and exposes its file table atomically.
 * @param image Borrowed boot memory that remains valid for the mount's lifetime.
 * @param capacity Readable length at image.
 * @return True for a complete, checksummed image with valid records.
 */
bool MountRomFiles(const unsigned char* image, size_t capacity) noexcept {
    g_file_count = 0;
    __builtin_memset(g_index, 0, sizeof(g_index));
    if (!HasHeader(image, capacity)) {
        return false;
    }

    const size_t   size      = Read32(image + 12);
    const unsigned count     = Read32(image + 16);
    const size_t   dataStart = kHeaderBytes + count * kRecordBytes;
    if (count > kMaximumFiles || size < dataStart || size > capacity ||
        Checksum(image + 12, size - 12) != Read32(image + 8)) {
        return false;
    }

    /*
     * Validate all extents before publishing a count. Multiple diagnostic names may share bytes.
     */
    for (unsigned index = 0; index < count; ++index) {
        const unsigned char* record = image + kHeaderBytes + index * kRecordBytes;
        const char*          name   = reinterpret_cast<const char*>(record);
        const size_t         offset = Read32(record + kNameBytes);
        const size_t         length = Read32(record + kNameBytes + 4);
        const uint32_t       launch = Read32(record + kNameBytes + 8);
        const uint32_t       flags  = Read32(record + kNameBytes + 12);
        if (!IsValidName(name) || offset < dataStart || offset > size || length > size - offset ||
            launch > static_cast<unsigned>(Abi::Program::EXTERNAL) ||
            (flags & ~(kExecutable | kCompatAbi)) != 0 ||
            ((flags & kCompatAbi) != 0 &&
             ((flags & kExecutable) == 0 ||
              launch != static_cast<unsigned>(Abi::Program::EXTERNAL)))) {
            return false;
        }

        const unsigned bucket = Bucket(name);
        if (g_index[bucket]) {
            return false;
        }
        g_index[bucket]            = index + 1;
        const unsigned char* bytes = image + offset;
        g_files[index]             = {
            name,
            bytes,
            bytes + length,
            static_cast<Abi::Program>(launch),
            (flags & kExecutable) != 0,
            (flags & kCompatAbi) != 0};
    }
    g_file_count = count;
    return true;
}

/**
 * @brief Resolves an index in the mounted directory.
 * @param index File index.
 * @return Stable mounted file or null at end.
 */
const RomFile* GetRomFile(unsigned index) noexcept {
    return index < g_file_count ? &g_files[index] : nullptr;
}

/**
 * @brief Looks up a basename in the immutable system mount.
 * @param name Borrowed basename.
 * @return Directory index or -1.
 */
int FindRomFile(const char* name) noexcept {
    return g_file_count ? static_cast<int>(g_index[Bucket(name)]) - 1 : -1;
}

}  // namespace XOS::MiniOS::Detail
