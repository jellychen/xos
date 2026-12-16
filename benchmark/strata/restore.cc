/**
 * @file restore.cc
 * @brief Recover file data after deleting, clearing, truncating and reusing one path.
 */

#include <components/strata/fs/dev.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <random>

namespace {

using namespace XOS::Strata;
using Bytes = std::vector<unsigned char>;

/**
 * @brief Report an invariant failure without hiding the original errno.
 * @param valid True when this observation agrees with the independent model.
 * @param line Source line for diagnostics.
 */
void Check(bool valid, int line) {
    if (!valid) {
        std::fprintf(stderr, "Restore check failed at %d, errno %d\n", line, errno);
        std::abort();
    }
}

#define STRATA_CHECK(expr) Check((expr), __LINE__)

/**
 * @brief Distinguish path absence, zero bytes and every retained prefix including EOF.
 * @param volume Current volume.
 * @param version Snapshot identifier or zero for the selected workspace.
 * @param expected Independent reference bytes, null for an absent path.
 * @param identity Expected file identity for existing paths.
 */
void Match(Volume& volume, std::int64_t version, const Bytes* expected, std::int64_t identity) {
    Version    info;
    const auto status =
        version ? volume.StatVersion("/data", version, info) : volume.Stat("/data", info);
    if (!expected) {
        STRATA_CHECK(status < 0 && errno == ENOENT);
        Bytes bytes(1);
        if (version) {
            STRATA_CHECK(
                volume.PreadVersion("/data", version, bytes.data(), 1, 0) < 0 && errno == ENOENT);
        } else {
            STRATA_CHECK(volume.ReadFile("/data", bytes) < 0 && errno == ENOENT);
        }
        return;
    }
    STRATA_CHECK(
        status == 0 && info.identity_ == identity &&
        info.size_ == static_cast<std::int64_t>(expected->size()));
    Bytes bytes;
    if (version) {
        bytes.resize(expected->size() + 1);
        STRATA_CHECK(
            volume.PreadVersion("/data", version, bytes.data(), bytes.size(), 0) == info.size_);
        bytes.resize(expected->size());
    } else {
        STRATA_CHECK(volume.ReadFile("/data", bytes) == 0);
    }
    STRATA_CHECK(bytes == *expected);
}

/**
 * @brief Exercise the default segment boundary, stale tails and reuse of the deleted name.
 * @param file Unique disposable host path.
 * @param backend Storage format under test.
 */
void Restore(const std::filesystem::path& file, MetadataBackend backend) {
    Options options{.metadata_backend_ = backend, .log_wal_ = false};
    options.gc_interval_ms_        = 0;
    options.writeback_interval_ms_ = 0;
    const auto   total             = options.block_size_ + 2 * options.page_size_ + 113;
    const auto   keep              = options.block_size_ - options.page_size_ - 19;
    Bytes        original(total), replacement(total / 3), empty;
    std::mt19937 random(427);
    auto         next = [&] { return static_cast<unsigned char>(random()); };
    std::generate(original.begin(), original.end(), next);
    std::generate(replacement.begin(), replacement.end(), next);
    const Bytes shorter(original.begin(), original.begin() + keep);
    auto        extended = shorter;
    extended.resize(total);
    const std::array<const Bytes*, 7> images{
        &original, &shorter, &extended, &empty, nullptr, &replacement, &empty};
    std::array<std::int64_t, 7> versions{};
    Version                     first, second;
    {
        Volume volume;
        STRATA_CHECK(volume.Attach(file, options) == 0);
        auto save = [&](int step, const char* label) {
            STRATA_CHECK(Dev::CreateVersion(volume, versions[step], label) == Dev::Status::SUCCESS);
            Match(volume, 0, images[step], step < 5 ? first.identity_ : second.identity_);
        };
        int fd = volume.Open("/data", O_CREAT | O_EXCL | O_RDWR, 0640);
        STRATA_CHECK(fd >= 0 && volume.Write(fd, original.data(), original.size()) == total);
        STRATA_CHECK(volume.Close(fd) == 0 && volume.Stat("/data", first) == 0);
        save(0, "original");

        /*
         * Remove part of one page and a whole segment. Extending to the original
         * length must not expose the removed suffix in the new workspace.
         */
        STRATA_CHECK(volume.Truncate("/data", keep) == 0);
        save(1, "short");
        STRATA_CHECK(volume.Truncate("/data", total) == 0);
        save(2, "zero extension");
        STRATA_CHECK(volume.Rollback(versions[0]) == 0);
        fd = volume.Open("/data", O_RDWR);
        STRATA_CHECK(fd >= 0 && volume.Ftruncate(fd, 0) == 0 && volume.Close(fd) == 0);
        save(3, "empty");
        STRATA_CHECK(volume.Rollback(versions[0]) == 0);
        STRATA_CHECK(volume.Unlink("/data") == 0);
        save(4, "deleted");

        /*
         * A new file of the same name cannot acquire the old identity or its
         * data. Clear the replacement through a second, independent API.
         */
        fd = volume.Open("/data", O_CREAT | O_EXCL | O_RDWR, 0600);
        STRATA_CHECK(
            fd >= 0 && volume.Write(fd, replacement.data(), replacement.size()) ==
                           static_cast<std::int64_t>(replacement.size()));
        STRATA_CHECK(volume.Close(fd) == 0 && volume.Stat("/data", second) == 0);
        STRATA_CHECK(first.identity_ != second.identity_);
        save(5, "replacement");
        fd = volume.Open("/data", O_TRUNC | O_WRONLY);
        STRATA_CHECK(fd >= 0 && volume.Close(fd) == 0);
        save(6, "open truncate");
        STRATA_CHECK(volume.TriggerMaintenance() == 0 && volume.WaitForMaintenance() == 0);
        STRATA_CHECK(volume.Compact() == 0 && volume.VerifyStorage() == 0);
        STRATA_CHECK(volume.Shutdown() == 0);
    }
    options.cache_bytes_ = 0;
    int previous         = 6;
    for (int step : {0, 4, 0, 3, 0, 1, 0, 2, 5, 6, 5, 0}) {
        /*
         * Check the persisted selector before any rollback. Then walk history
         * without changing that selector and persist the next one after GC.
         */
        Volume volume;
        STRATA_CHECK(volume.Attach(file, options) == 0);
        Match(volume, 0, images[previous], previous < 5 ? first.identity_ : second.identity_);
        const auto identity = step < 5 ? first.identity_ : second.identity_;
        Match(volume, versions[step], images[step], identity);
        STRATA_CHECK(volume.Rollback(versions[step]) == 0);
        Match(volume, 0, images[step], identity);
        STRATA_CHECK(volume.TriggerMaintenance() == 0 && volume.WaitForMaintenance() == 0);
        STRATA_CHECK(volume.Shutdown() == 0);
        previous = step;
    }
    Volume reopened;
    STRATA_CHECK(reopened.Attach(file, options) == 0 && reopened.VerifyStorage() == 0);
    Match(reopened, 0, &original, first.identity_);
    std::vector<Snapshot> retained;
    STRATA_CHECK(reopened.Snapshots(retained) == 0 && retained.size() == images.size());
    STRATA_CHECK(reopened.Shutdown() == 0);
    std::printf(
        "Verified %s with seven versions and twelve durable switches.\n",
        backend == MetadataBackend::LOG ? "LOG" : "SQLite");
}

}

/**
 * @brief Verify every enabled metadata format on separate temporary volumes.
 * @return Zero after checking old and new file identities and every recovered byte.
 */
int main() {
    auto root = std::filesystem::temp_directory_path() /
                ("strata-restore-" + std::to_string(std::random_device{}()));
    STRATA_CHECK(std::filesystem::create_directory(root));
#ifndef STRATA_NO_SQLITE
    Restore(root / "sqlite", MetadataBackend::SQLITE);
#endif
#ifndef STRATA_NO_METADATA
    Restore(root / "log", MetadataBackend::LOG);
#endif
    STRATA_CHECK(std::filesystem::remove_all(root) > 0);
    return 0;
}
