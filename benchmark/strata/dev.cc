/**
 * @file dev.cc
 * @brief Exercise the installed C++ interface without private filesystem headers.
 */

#include <components/strata/fs/dev.h>
#include <components/strata/platform/features.h>

#include <cstdio>
#include <cstdlib>
#include <random>

namespace {

using namespace XOS::Strata;

/**
 * @brief Fail a consumer check with its original errno and line number.
 * @param ok Required result.
 * @param line Source location of the condition.
 */
void Check(bool ok, int line) {
    if (!ok) {
        std::fprintf(stderr, "Public Strata API failed at line %d, errno %d\n", line, errno);
        std::abort();
    }
}

#define STRATA_EXPECT(expr) Check((expr), __LINE__)

/**
 * @brief Create a volume with the public defaults and check its persistence policy.
 * @param file New volume in the test directory.
 */
void Defaults(const std::filesystem::path& file) {
    /*
     * Invalid slice bounds must be rejected before creating a volume.
     */
    for (int count : {-1, 65537}) {
        Options invalid;
        invalid.writeback_slice_files_ = count;
        Volume rejected;
        STRATA_EXPECT(rejected.Attach(file, invalid) < 0 && errno == EINVAL);
        STRATA_EXPECT(!std::filesystem::exists(file));
    }
    Volume  volume;
    Options effective;
    STRATA_EXPECT(volume.Attach(file) == 0 && volume.Settings(effective) == 0);
    STRATA_EXPECT(effective.workspace_ && !effective.unsafe_no_sync_);
#ifdef STRATA_NO_METADATA
    STRATA_EXPECT(effective.metadata_backend_ == MetadataBackend::SQLITE && !effective.log_wal_);
#else
    STRATA_EXPECT(effective.metadata_backend_ == MetadataBackend::LOG && !effective.log_wal_);
    STRATA_EXPECT(effective.metadata_memory_bytes_ == Options::max_metadata_bytes_);
    STRATA_EXPECT(effective.metadata_checkpoint_bytes_ == (4LL << 20));
#endif
    const int fd = volume.Open("/default", O_CREAT | O_RDWR);
    STRATA_EXPECT(fd >= 0 && volume.Write(fd, "wal", 3) == 3);
    std::int64_t buffered = 0;
    STRATA_EXPECT(volume.PendingBytes(buffered) == 0);
    STRATA_EXPECT(effective.writeback_bytes_ == Options::default_cache_bytes_);
    STRATA_EXPECT(effective.writeback_interval_ms_ == 1000 && effective.writeback_files_ == 65536);
    STRATA_EXPECT(effective.writeback_slice_files_ == 4096);
    STRATA_EXPECT(effective.spill_wal_bytes_ == (256LL << 20));
    STRATA_EXPECT(effective.metadata_batch_size_ == 2048 && buffered > 0);
    STRATA_EXPECT(volume.Fsync(fd) == 0 && volume.PendingBytes(buffered) == 0 && !buffered);
    STRATA_EXPECT(volume.Close(fd) == 0);
    STRATA_EXPECT(volume.Shutdown() == 0);

    Volume                     reader;
    std::vector<unsigned char> bytes;
    STRATA_EXPECT(reader.Attach(file) == 0 && reader.ReadFile("/default", bytes) == 0);
    STRATA_EXPECT(bytes == std::vector<unsigned char>({'w', 'a', 'l'}));
    STRATA_EXPECT(reader.VerifyStorage() == 0 && reader.Shutdown() == 0);
    STRATA_EXPECT(std::filesystem::remove(file));
}

/**
 * @brief Exercise relative paths, deferred errors and snapshot views as a consumer.
 * @param file Private path for a fresh volume.
 */
void Exercise(const std::filesystem::path& file) {
    /*
     * Deferred ENOSPC on Close specifically exercises in-process buffering.
     */
    Options options{.log_wal_ = false};
    options.compression_ = 0;
    Volume volume;
    STRATA_EXPECT(volume.Attach(file, options) == 0);
    STRATA_EXPECT(volume.Settings(options) == 0 && options.writeback_bytes_ == 128LL * 1024 * 1024);
    const auto support = Platform::Capabilities();
    STRATA_EXPECT(!support.drive_ || support.directory_);
    STRATA_EXPECT(Dev::ShredFile(volume, "/example") == Dev::Status::UNSUPPORTED);
    STRATA_EXPECT(Dev::ShredDirectory(volume, "/") == Dev::Status::ACCESS_DENIED);
    Posix                      session(volume);
    int                        fd = session.Open("example", O_CREAT | O_RDWR, 0600);
    std::vector<unsigned char> body(65536, 'a');
    STRATA_EXPECT(fd >= 0 && session.Write(fd, body.data(), body.size()) == 65536);

#ifndef STRATA_NO_HISTORY
    std::int64_t id = 0;
    STRATA_EXPECT(Dev::CreateVersion(volume, id, "before") == Dev::Status::SUCCESS);
    auto saved = id;
    STRATA_EXPECT(
        Dev::CreateVersion(volume, id, "unchanged") == Dev::Status::NO_CHANGES && id == saved);
    std::vector<Snapshot> snapshots;
    STRATA_EXPECT(
        Dev::GetVersions(volume, snapshots) == Dev::Status::SUCCESS && snapshots.size() == 1);
    STRATA_EXPECT(snapshots.front().version_ == id);
#endif

    /*
     * Restrict physical growth after initialization. The failed close must keep
     * the session handle valid until the caller can release the limit and retry.
     */
    Space space;
    STRATA_EXPECT(volume.Usage(space) == 0 && volume.SetCapacity(space.volume_) == 0);
    STRATA_EXPECT(session.Pwrite(fd, "b", 1, 0) == 1);
    STRATA_EXPECT(session.Close(fd) < 0 && errno == ENOSPC);
    STRATA_EXPECT(volume.SetCapacity(0) == 0 && Dev::Flush(volume) == Dev::Status::SUCCESS);
    STRATA_EXPECT(session.Close(fd) == 0);
    char value = 0;
    fd         = session.Open("example", O_RDONLY);
    STRATA_EXPECT(fd >= 0 && session.Read(fd, &value, 1) == 1 && value == 'b');
    STRATA_EXPECT(session.Close(fd) == 0);

#ifndef STRATA_NO_HISTORY
    std::vector<Version> history;
    STRATA_EXPECT(volume.History("/example", history) == 0 && history.size() == 1);
    STRATA_EXPECT(volume.PreadVersion("/example", history[0].snapshot_, &value, 1, 0) == 1);
    STRATA_EXPECT(value == 'a' && Dev::Rollback(volume, id) == Dev::Status::SUCCESS);
#endif
}

}

/**
 * @brief Use a new directory, verify the default durable reopen and remove test data.
 * @return Zero on success.
 */
int main() {
    std::error_code error;
    auto            root = std::filesystem::temp_directory_path(error) /
                           ("strata-dev-" + std::to_string(std::random_device{}()));
    STRATA_EXPECT(!error && std::filesystem::create_directory(root, error));
    auto file = root / "volume";
    Defaults(root / "defaults");
    Exercise(file);
    {
        Volume  volume;
        Options effective;
        STRATA_EXPECT(volume.Attach(file) == 0 && volume.Settings(effective) == 0);
        STRATA_EXPECT(
            effective.workspace_ && !effective.unsafe_no_sync_ &&
            effective.writeback_interval_ms_ == 1000);
        std::vector<unsigned char> body;
        STRATA_EXPECT(volume.ReadFile("/example", body) == 0 && body.size() == 65536);
#ifdef STRATA_NO_HISTORY
        STRATA_EXPECT(body.front() == 'b');
#else
        STRATA_EXPECT(body.front() == 'a');
#endif
    }
    STRATA_EXPECT(std::filesystem::remove(file, error) && std::filesystem::remove(root, error));
    return 0;
}
