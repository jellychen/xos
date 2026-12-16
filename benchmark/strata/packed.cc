/**
 * @file packed.cc
 * @brief Verify LOG stream boundaries, format compatibility and multi-extent transactions.
 */

#include <components/strata/fs/dev.h>

#include "../../components/strata/fs/container.h"
#include "../../components/strata/fs/metadata/layout.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <random>

namespace {

using namespace XOS::Strata;
using Layout = Detail::Metadata::Layout;
using Number = Detail::Number;
using Path   = std::filesystem::path;
using Bytes  = std::vector<unsigned char>;

/**
 * @brief Report the first broken placement, transaction or content invariant.
 * @param valid Required condition.
 * @param line Source line of the condition.
 */
void Check(bool valid, int line) {
    if (!valid) {
        std::fprintf(stderr, "Packed volume check failed at line %d, errno %d\n", line, errno);
        std::abort();
    }
}

#define STRATA_CHECK(expr) Check((expr), __LINE__)

/**
 * @brief Check all address transitions without allocating a multi-terabyte volume.
 */
void Boundaries() {
    Layout layout;
    layout.count_    = 2;
    layout.stops_[1] = Layout::unit_;
    for (unsigned i = 2; i < Layout::limit_; ++i) {
        layout.Grow(Layout::Boundary(i) + 1, Number(i / 2 + 1) * Layout::unit_ - 1);
    }
    STRATA_CHECK(layout.count_ == Layout::limit_);
    std::array<unsigned char, 8 * Layout::limit_> bytes{};
    layout.Encode(bytes.data());
    Layout decoded;
    STRATA_CHECK(decoded.Decode(bytes.data(), layout.count_));
    STRATA_CHECK(decoded.stops_ == layout.stops_);
    STRATA_CHECK(!decoded.Decode(bytes.data(), layout.count_ + 1));
    for (unsigned i = 0; i < layout.count_; ++i) {
        const auto start = Layout::Boundary(i);
        const auto end   = Layout::Boundary(i + 1);
        const auto stop  = layout.stops_[i];
        Number     span  = Detail::kIndexCapacity;
        STRATA_CHECK(decoded.Locate(true, start, span) == start + stop);
        STRATA_CHECK(span == end - start);
        STRATA_CHECK(decoded.Locate(true, end - 1, span) == end - 1 + stop && span == 1);
        STRATA_CHECK(decoded.Available(end + stop - 1) == end - 1);
        STRATA_CHECK(decoded.Available(end + stop) == end);
        if (!i || stop > layout.stops_[i - 1]) {
            if (stop) {
                span = 11;
                STRATA_CHECK(
                    decoded.Locate(false, stop - 1, span) == start + stop - 1 && span == 1);
            }
        }
        if (i + 1 == layout.count_ || stop < layout.stops_[i + 1]) {
            STRATA_CHECK(decoded.Locate(false, stop, span) == end + stop);
        }
    }
    Number span = 4096;
    STRATA_CHECK(decoded.Locate(true, Detail::kIndexCapacity, span) == -1);
    STRATA_CHECK(
        decoded.Locate(false, Detail::kCapacity - 1, span) ==
        Detail::kCapacity + Detail::kIndexCapacity - 1);
    bytes[16] = 1;
    STRATA_CHECK(!decoded.Decode(bytes.data(), layout.count_));
}

/**
 * @brief Write, close and verify the complete operation under the caller's transaction.
 * @param volume Open workspace.
 * @param bytes Complete image of the file.
 */
void Write(Volume& volume, const Bytes& bytes) {
    const int fd = volume.Open("/data", O_WRONLY | O_CREAT | O_TRUNC);
    STRATA_CHECK(fd >= 0);
    STRATA_CHECK(volume.Write(fd, bytes.data(), bytes.size()) == static_cast<Number>(bytes.size()));
    STRATA_CHECK(volume.Close(fd) == 0);
}

/**
 * @brief Ensure old and new readers select the codec and layout recorded on creation.
 * @param file Private path of a new volume.
 * @param packed True for M4 and false for M3.
 * @param zstd Prefer Zstandard when the build supports it.
 */
void Compatibility(const Path& file, bool packed, bool zstd) {
    Options options;
    options.packed_log_ = packed;
    options.zstd_       = zstd;
    const Bytes expected(3 * Layout::unit_, 'a');
    {
        Volume volume;
        STRATA_CHECK(volume.Attach(file, options) == 0);
        Write(volume, expected);
        STRATA_CHECK(volume.Shutdown() == 0);
    }
    {
        std::ifstream       stream(file, std::ios::binary);
        std::array<char, 8> magic{};
        STRATA_CHECK(stream.read(magic.data(), magic.size()).good());
        STRATA_CHECK(!std::memcmp(magic.data(), packed ? "STRATAM4" : "STRATAM3", magic.size()));
    }
    options.packed_log_ = !packed;
    options.zstd_       = !zstd;
    Options effective;
    Volume  volume;
    STRATA_CHECK(volume.Attach(file, options) == 0 && volume.Settings(effective) == 0);
    STRATA_CHECK(effective.packed_log_ == packed);
    STRATA_CHECK(effective.zstd_ == (packed && zstd && Options{}.zstd_));
    Bytes actual;
    STRATA_CHECK(volume.ReadFile("/data", actual) == 0 && actual == expected);
    STRATA_CHECK(volume.Shutdown() == 0);
}

#ifndef STRATA_NO_DEDUPLICATION
#ifndef STRATA_NO_COMPRESSION
/**
 * @brief An inserted line must preserve historical text and share the shifted suffix.
 * @param path Fresh packed volume.
 */
void ShiftedText(const Path& path) {
    Options options;
    options.cache_bytes_    = 0;
    options.gc_interval_ms_ = 0;
    options.workspace_      = false;
    std::string source;
    for (int i = 0; i < 16000; ++i) {
        source += "The next record has a stable identifier " + std::to_string(i) + "\n";
    }
    const Bytes base(source.begin(), source.end());
    source.insert(1873, "A new line for this revision\n");
    const Bytes shifted(source.begin(), source.end());
    Number      before = 0, after = 0;
    {
        Volume volume;
        STRATA_CHECK(volume.Attach(path, options) == 0);
        Write(volume, base);
        STRATA_CHECK(volume.CreateSnapshot(before) == 0);
        Space first, second;
        STRATA_CHECK(volume.Usage(first) == 0 && first.payload_ > 0);
        Write(volume, shifted);
        STRATA_CHECK(volume.CreateSnapshot(after) == 0);
        STRATA_CHECK(volume.Usage(second) == 0 && second.payload_ < first.payload_ * 3 / 2);
        STRATA_CHECK(volume.Compact() == 0 && volume.Shutdown() == 0);
    }
    /*
     * Model an interrupted sparse extension before any corresponding payload,
     * metadata or new root arrived. Readers must ignore the unpublished suffix.
     */
    const auto      size = std::filesystem::file_size(path);
    std::error_code error;
    std::filesystem::resize_file(path, size + 135330, error);
    STRATA_CHECK(!error);
    Volume volume;
    STRATA_CHECK(volume.Attach(path, options) == 0);
    Bytes actual;
    for (auto id : {before, after, before, after}) {
        STRATA_CHECK(volume.Rollback(id) == 0 && volume.ReadFile("/data", actual) == 0);
        STRATA_CHECK(actual == (id == before ? base : shifted));
    }
    STRATA_CHECK(volume.SetRetention(1) == 0 && volume.Compact() == 0);
    STRATA_CHECK(volume.ReadFile("/data", actual) == 0 && actual == shifted);
    STRATA_CHECK(volume.VerifyStorage() == 0 && volume.Shutdown() == 0);
}
#endif

/**
 * @brief Retain unaligned bytes after removing the source, patching, pruning and collecting.
 * @param file Fresh packed volume on a private host path.
 */
void Shifted(const Path& file) {
    Options options;
    options.compression_    = 0;
    options.gc_interval_ms_ = 0;
    options.cache_bytes_    = 0;
    options.workspace_      = false;
    Bytes           source(4 * Layout::unit_);
    std::mt19937_64 random(439);
    for (std::size_t i = 0; i < source.size(); i += 8) {
        const auto word = random();
        std::memcpy(source.data() + i, &word, 8);
    }
    Bytes shifted(9173, 41), actual;
    shifted.insert(shifted.end(), source.begin(), source.end());
    shifted[212631] ^= 7;
    auto edited = shifted;
    edited[270991] ^= 73;
    Number retained = 0, patched = 0;
    {
        Volume volume;
        STRATA_CHECK(volume.Attach(file, options) == 0);
        Write(volume, source);
        STRATA_CHECK(volume.Rename("/data", "/source") == 0);
        Write(volume, shifted);
        Space usage;
        STRATA_CHECK(volume.Usage(usage) == 0 && usage.payload_ < 5 * Layout::unit_);
        STRATA_CHECK(volume.Unlink("/source") == 0);
        STRATA_CHECK(volume.CreateSnapshot(retained) == 0);
        const int fd = volume.Open("/data", O_RDWR);
        STRATA_CHECK(fd >= 0 && volume.Pwrite(fd, &edited[270991], 1, 270991) == 1);
        STRATA_CHECK(volume.Close(fd) == 0 && volume.CreateSnapshot(patched) == 0);
        STRATA_CHECK(volume.Compact() == 0 && volume.VerifyStorage() == 0);
        STRATA_CHECK(volume.Shutdown() == 0);
    }
    {
        options.span_deduplication_ = false;
        Volume volume;
        STRATA_CHECK(volume.Attach(file, options) == 0 && volume.VerifyStorage() == 0);
        STRATA_CHECK(volume.ReadFile("/data", actual) == 0 && actual == edited);
        STRATA_CHECK(volume.Rollback(retained) == 0);
        STRATA_CHECK(volume.ReadFile("/data", actual) == 0 && actual == shifted);
        STRATA_CHECK(volume.Rollback(patched) == 0);
        STRATA_CHECK(volume.ReadFile("/data", actual) == 0 && actual == edited);
        STRATA_CHECK(volume.SetRetention(1) == 0 && volume.Unlink("/data") == 0);
        Number empty = 0;
        STRATA_CHECK(volume.CreateSnapshot(empty) == 0 && volume.Compact() == 0);
        Space usage;
        STRATA_CHECK(volume.Usage(usage) == 0 && !usage.payload_ && !usage.content_end_);
        STRATA_CHECK(volume.VerifyStorage() == 0 && volume.Shutdown() == 0);
    }
}
#endif

/**
 * @brief Force index growth after payload writes and undo an unpublished spill.
 * @param file New volume path.
 */
void Transactions(const Path& file) {
    Options options;
    options.page_size_                 = 512;
    options.metadata_checkpoint_bytes_ = 128 << 10;
    options.workspace_                 = false;
    options.gc_interval_ms_            = 0;
    options.cache_bytes_               = 0;
    Bytes           original(3 * Layout::unit_, 'x'), large(24 * Layout::unit_), actual;
    std::mt19937_64 random(128);
    for (std::size_t i = 0; i < large.size(); i += 8) {
        const auto word = random();
        std::memcpy(large.data() + i, &word, 8);
    }
    std::int64_t first = 0, second = 0;
    {
        Volume volume;
        STRATA_CHECK(volume.Attach(file, options) == 0);
        Write(volume, original);
        STRATA_CHECK(volume.CreateSnapshot(first) == 0);
        STRATA_CHECK(volume.Batch([&](Volume& transaction) {
            Write(transaction, large);
            return -1;
        }) < 0 && errno == ECANCELED);
        STRATA_CHECK(volume.ReadFile("/data", actual) == 0 && actual == original);
        STRATA_CHECK(volume.Reclaim() == 0 && volume.Shutdown() == 0);
    }
    {
        Volume volume;
        STRATA_CHECK(volume.Attach(file, options) == 0 && volume.ReadFile("/data", actual) == 0);
        STRATA_CHECK(actual == original);
        Write(volume, large);
        STRATA_CHECK(volume.CreateSnapshot(second) == 0);
        Space usage;
        STRATA_CHECK(volume.Usage(usage) == 0 && usage.metadata_pages_ > Layout::Boundary(2));
        STRATA_CHECK(volume.Truncate("/data", 0) == 0 && volume.Compact() == 0);
        STRATA_CHECK(volume.Shutdown() == 0);
    }
    {
        Volume volume;
        STRATA_CHECK(volume.Attach(file) == 0 && volume.ReadFile("/data", actual) == 0);
        STRATA_CHECK(actual.empty());
        actual.resize(large.size());
        STRATA_CHECK(
            volume.PreadVersion("/data", second, actual.data(), actual.size(), 0) ==
                static_cast<Number>(large.size()) &&
            actual == large);
        STRATA_CHECK(volume.Rollback(first) == 0 && volume.ReadFile("/data", actual) == 0);
        STRATA_CHECK(actual == original);
        STRATA_CHECK(volume.Rollback(second) == 0 && volume.ReadFile("/data", actual) == 0);
        STRATA_CHECK(actual == large);
        STRATA_CHECK(volume.VerifyStorage() == 0 && volume.Shutdown() == 0);
    }
}

/**
 * @brief Generate repeatable random, compressible, shifted and zero-filled regions.
 * @param index Revision number within the test corpus.
 * @return Complete file expected for that revision.
 */
Bytes Fixture(unsigned index) {
    Bytes        bytes((2U << 20) + 37);
    std::mt19937 random(314159);
    for (unsigned i = 0; i < (1U << 20); ++i) {
        bytes[i + index] = static_cast<unsigned char>(random());
    }
    for (unsigned i = 1U << 21; i > (5U << 18); --i) {
        bytes[i] = static_cast<unsigned char>((i + index) % 23);
    }
    if (index == 2) {
        std::fill(bytes.begin() + 33, bytes.begin() + 131071, 0);
    }
    return bytes;
}

/**
 * @brief Exchange an on-disk volume between independent builds of the same codec.
 * @param folder Fresh directory for production, existing directory for consumption.
 * @param root Fresh private directory for all recovery and rollback operations.
 * @param create True only when creating the corpus.
 * @param zstd Request Zstandard for a new fixture when compiled in.
 */
void Exchange(const Path& folder, const Path& root, bool create, bool zstd) {
    Volume     volume;
    const auto source = folder / "fixture.strata";
    if (create) {
        STRATA_CHECK(std::filesystem::create_directory(folder));
        Options options;
        options.zstd_ = zstd;
        STRATA_CHECK(volume.Attach(source, options) == 0);
        for (unsigned i = 0; i < 3; ++i) {
            Write(volume, Fixture(i));
            std::int64_t id = 0;
            STRATA_CHECK(volume.CreateSnapshot(id, std::to_string(i)) == 0);
        }
    } else {
        const auto file = root / "copy";
        STRATA_CHECK(std::filesystem::copy_file(source, file));
        STRATA_CHECK(volume.Attach(file) == 0);
        std::vector<Snapshot> history;
        Bytes                 actual;
        STRATA_CHECK(volume.Snapshots(history) == 0 && history.size() == 3);
        STRATA_CHECK(volume.ReadFile("/data", actual) == 0 && actual == Fixture(2));
        for (unsigned i : {1U, 0U, 2U}) {
            const auto entry =
                std::find_if(history.begin(), history.end(), [&](const auto& snapshot) {
                    return snapshot.label_ == std::to_string(i);
                });
            STRATA_CHECK(entry != history.end());
            const auto expected = Fixture(i);
            STRATA_CHECK(
                volume.ReadFileVersion("/data", entry->version_, actual) == 0 &&
                actual == expected);
            STRATA_CHECK(volume.Rollback(entry->version_) == 0);
            STRATA_CHECK(volume.ReadFile("/data", actual) == 0 && actual == expected);
        }
    }
    STRATA_CHECK(volume.VerifyStorage() == 0 && volume.Shutdown() == 0);
    std::printf(
        "fixture %s %s passed\n", create ? "write" : "read", folder.filename().string().c_str());
}

}

/**
 * @brief Exercise address, version, rollback and compatibility invariants on private files.
 * @param argc Argument count.
 * @param argv Optional --emit, --emit-zstd or --read and the exchange directory.
 * @return Zero after all checks pass.
 */
int main(int argc, char** argv) {
    STRATA_CHECK(argc == 1 || argc == 3);
    const auto root = std::filesystem::temp_directory_path() /
                      ("strata-packed-" + std::to_string(std::random_device{}()));
    STRATA_CHECK(std::filesystem::create_directory(root));
    if (argc == 3) {
        const std::string_view mode = argv[1];
        STRATA_CHECK(
            mode == "--emit" || mode == "--read" || (mode == "--emit-zstd" && Options{}.zstd_));
        Exchange(argv[2], root, mode != "--read", mode == "--emit-zstd");
        STRATA_CHECK(std::filesystem::remove_all(root) > 0);
        return 0;
    }
    Boundaries();
    Compatibility(root / "legacy", false, true);
    Compatibility(root / "packed", true, false);
    Compatibility(root / "default", true, Options{}.zstd_);
    Transactions(root / "snapshots");
#ifndef STRATA_NO_DEDUPLICATION
    Shifted(root / "shifted");
#ifndef STRATA_NO_COMPRESSION
    ShiftedText(root / "shifted-text");
#endif
#endif
    STRATA_CHECK(std::filesystem::remove_all(root) > 0);
    return 0;
}
