/**
 * @file wal.cc
 * @brief Exercise acknowledged WAL writes, incomplete transactions and protected history.
 */

#include <components/strata/fs/dev.h>
#include <components/strata/fs/dev-cxx.h>
#include <components/strata/fs/container.h>
#include <components/strata/fs/profile.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <random>
#include <string_view>
#include <thread>

#ifdef STRATA_TEST_FORK
#include <csignal>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace {

using namespace XOS::Strata;
using Path  = std::filesystem::path;
using Bytes = std::vector<unsigned char>;

/**
 * @brief Stop without publishing a failing writer through its destructor.
 * @param valid Required invariant.
 * @param line Line number of the failed check.
 */
void Check(bool valid, int line) {
    if (!valid) {
        std::fprintf(stderr, "WAL check failed at %d, errno %d\n", line, errno);
        std::abort();
    }
}

#define STRATA_CHECK(expr) Check((expr), __LINE__)

/**
 * @brief Make the only automatic boundary the configured capacity.
 * @return Settings used by every writer and by the recovery tests.
 */
Options Settings() {
    Options options;
    options.metadata_backend_      = MetadataBackend::LOG;
    options.log_wal_               = true;
    options.writeback_interval_ms_ = 0;
    options.gc_interval_ms_        = 0;
    options.compression_           = 0;
    options.page_size_             = 4096;
    return options;
}

/**
 * @brief Resolve a byte in either initial M4 extent for deliberate damage tests.
 * @param metadata Select a redo frame instead of payload.
 * @param offset Logical offset in the selected stream.
 * @return Absolute byte address in a newly created packed volume.
 */
Detail::Number InitialAddress(bool metadata, Detail::Number offset) {
    Detail::Metadata::Layout layout;
    layout.count_           = 2;
    layout.stops_[1]        = layout.unit_;
    Detail::Number length   = 1;
    const auto     position = layout.Locate(metadata, offset, length);
    STRATA_CHECK(position >= 0);
    return Detail::kHeader + position;
}

/**
 * @brief Inspect logical WAL depth without forcing publication.
 * @param volume Open volume.
 * @return Number of complete transactions since the last root rotation.
 */
std::int64_t Pending(Volume& volume) {
    Space space;
    STRATA_CHECK(volume.Usage(space) == 0);
    return space.wal_transactions_;
}

#ifndef STRATA_NO_HISTORY
/**
 * @brief A torn text merge must also hide a later branch pointing at the new head.
 * @param root Private directory holding a test image and disposable recovery copies.
 */
void MergePrefix(const Path& root) {
    using namespace XOS::Strata::Detail;
    using Dev::Status;
    using Dev::Workspace;
    const auto file    = root / "merge";
    auto       options = Settings();
    options.log_wal_   = false;
    std::int64_t base = 0, left = 0, right = 0;
    {
        Workspace work;
        STRATA_CHECK(work.Open(file, options) == Status::SUCCESS);
        STRATA_CHECK(work.WriteFile("/doc", "a\nb\nc") == Status::SUCCESS);
        STRATA_CHECK(work.CreateVersion(base) == Status::SUCCESS);
        STRATA_CHECK(work.ForkBranch("left") == Status::SUCCESS);
        STRATA_CHECK(work.ForkBranch("right") == Status::SUCCESS);
        STRATA_CHECK(work.CheckoutBranch("left") == Status::SUCCESS);
        STRATA_CHECK(work.WriteFile("/doc", "A\nb\nc") == Status::SUCCESS);
        STRATA_CHECK(work.CreateVersion(left) == Status::SUCCESS);
        STRATA_CHECK(work.CheckoutBranch("right") == Status::SUCCESS);
        STRATA_CHECK(work.WriteFile("/doc", "a\nb\nC") == Status::SUCCESS);
        STRATA_CHECK(work.CreateVersion(right) == Status::SUCCESS);
        STRATA_CHECK(work.Shutdown() == Status::SUCCESS);
    }

    /*
     * Open a clean image to exercise the first merge after recovery. Disable only
     * the timer, then capture both completed records before either root is sealed.
     */
    BranchResult result;
    Bytes        image;
    Space        space;
    {
        Workspace work;
        STRATA_CHECK(work.Open(file, options) == Status::SUCCESS);
        STRATA_CHECK(work.MergeBranch("left", "right", result) == Status::SUCCESS);
        STRATA_CHECK(work.GetUsage(space) == Status::SUCCESS && space.wal_transactions_ == 1);
        STRATA_CHECK(space.metadata_pages_ == 0 && result.head_ > right);
        STRATA_CHECK(work.ForkBranch("after", "left") == Status::SUCCESS);
        Space after;
        STRATA_CHECK(work.GetUsage(after) == Status::SUCCESS && after.wal_transactions_ == 2);
        image.resize(std::filesystem::file_size(file));
        std::ifstream input(file, std::ios::binary);
        STRATA_CHECK(input.read(reinterpret_cast<char*>(image.data()), image.size()).good());
        input.close();
        STRATA_CHECK(work.Flush() == Status::SUCCESS);
        STRATA_CHECK(work.GetUsage(after) == Status::SUCCESS && !after.wal_transactions_);
        STRATA_CHECK(work.Shutdown() == Status::SUCCESS);
    }

    const auto footer = InitialAddress(
        true, Metadata::kPageBase + space.metadata_log_ - Metadata::WalPayload::footer_);
    STRATA_CHECK(footer >= 0 && footer + Metadata::WalPayload::footer_ <= space.volume_);
    const auto* marker = image.data() + footer;
    STRATA_CHECK(!std::memcmp(marker, "STRWAL01", 8));
    const auto start  = InitialAddress(false, Metadata::Get(marker + 24, 8));
    const auto length = Metadata::Get(marker + 32, 8);
    STRATA_CHECK(
        length == 5 && start >= 0 && static_cast<std::size_t>(start) + length <= image.size());
    const auto verify = [&](const Path& path, bool complete) {
        Workspace work;
        STRATA_CHECK(work.Open(path, options) == Status::SUCCESS);
        Branch branch;
        STRATA_CHECK(
            work.GetBranch("left", branch) == Status::SUCCESS &&
            branch.head_ == (complete ? result.head_ : left));
        STRATA_CHECK(
            work.GetBranch("right", branch) == Status::SUCCESS && branch.head_ == right &&
            branch.active_);
        STRATA_CHECK(
            work.GetBranch("after", branch) == (complete ? Status::SUCCESS : Status::NOT_FOUND));
        if (complete) {
            STRATA_CHECK(branch.head_ == result.head_);
        }
        std::vector<Snapshot> snapshots;
        STRATA_CHECK(work.GetVersions(snapshots) == Status::SUCCESS);
        STRATA_CHECK(snapshots.size() == (complete ? 4 : 3));
        const auto expect = [&](Number id, std::string_view value) {
            Bytes bytes;
            STRATA_CHECK(work.At(id).ReadFile("/doc", bytes) == Status::SUCCESS);
            STRATA_CHECK(std::ranges::equal(bytes, value));
        };
        expect(base, "a\nb\nc");
        expect(left, "A\nb\nc");
        expect(right, "a\nb\nC");
        if (complete) {
            expect(result.head_, "A\nb\nC");
        }
        STRATA_CHECK(work.VerifyStorage() == Status::SUCCESS);
        STRATA_CHECK(work.Shutdown() == Status::SUCCESS);
    };
    verify(file, true);
    const auto sample = root / "merge-prefix";
    const auto probe  = [&](Number offset) {
        if (offset >= 0) {
            image[offset] ^= 1;
        }
        std::ofstream copy(sample, std::ios::binary);
        copy.write(reinterpret_cast<const char*>(image.data()), image.size());
        copy.close();
        STRATA_CHECK(copy.good());
        if (offset >= 0) {
            image[offset] ^= 1;
        }
        verify(sample, offset < 0);
        verify(sample, offset < 0);
    };
    probe(-1);
    for (unsigned i = 0; i < length; ++i) {
        probe(start + i);
    }
    for (unsigned i = 0; i < Metadata::WalPayload::footer_; ++i) {
        probe(footer + i);
    }
    const auto frame = InitialAddress(true, Metadata::Get(marker + 16, 8));
    STRATA_CHECK(frame > 0 && frame + 8 < footer);
    for (unsigned i = 0; i < 8; ++i) {
        probe(frame + i);
    }
}
#endif

/**
 * @brief Check separation of ordinary requests, immediate file writes and explicit barriers.
 * @param file Private test container.
 */
void Boundaries(const Path& file) {
    for (int invalid = 0; invalid < 4; ++invalid) {
        auto options = Settings();
        if (invalid == 0) {
            options.metadata_backend_ = MetadataBackend::SQLITE;
        } else if (invalid == 1) {
            options.writeback_bytes_ = 0;
        } else if (invalid == 2) {
            options.workspace_ = false;
        } else {
            options.unsafe_no_sync_ = true;
        }
        Volume rejected;
        STRATA_CHECK(rejected.Attach(file, options) < 0 && !std::filesystem::exists(file));
    }

    Volume volume;
    STRATA_CHECK(volume.Attach(file, Settings()) == 0);
    Detail::Profile profile;
    Detail::current_profile = &profile;
    auto fd                 = volume.Open("/data", O_CREAT | O_RDWR);
    STRATA_CHECK(fd >= 0 && Pending(volume) == 1);
    const Bytes bytes(4096, 'a');
    STRATA_CHECK(volume.Write(fd, bytes.data(), bytes.size()) == 4096);
    STRATA_CHECK(volume.Pwrite(fd, "b", 1, 103) == 1);
    STRATA_CHECK(volume.Ftruncate(fd, 3071) == 0 && Pending(volume) == 4);
    STRATA_CHECK(volume.Close(fd) == 0 && volume.Rename("/data", "/renamed") == 0);
    STRATA_CHECK(Pending(volume) == 5);
#ifndef STRATA_NO_PERF
    STRATA_CHECK(profile.syncs_ == 0 && profile.wal_appends_ == 5);
#endif
    STRATA_CHECK(volume.Flush() == 0 && volume.Flush() == 0 && Pending(volume) == 0);
#ifndef STRATA_NO_PERF
    STRATA_CHECK(profile.syncs_ == 2);
#endif
    Detail::current_profile = nullptr;
    fd                      = volume.Open("/renamed", O_RDWR);
    STRATA_CHECK(fd >= 0 && volume.Pwrite(fd, "e", 1, 512) == 1);

    /*
     * A recycled hole can shorten the content tail and force an immediate
     * publication. Ensure Fsync also sees at least one pending namespace edit.
     */
    STRATA_CHECK(volume.Mkdir("/before-fsync") == 0 && Pending(volume) > 0);
    STRATA_CHECK(volume.Fsync(fd) == 0 && !Pending(volume));
    STRATA_CHECK(volume.Close(fd) == 0);
#ifdef O_SYNC
    fd = volume.Open("/renamed", O_RDWR | O_SYNC);
    STRATA_CHECK(fd >= 0 && volume.Write(fd, "a", 1) == 1 && !Pending(volume));
    STRATA_CHECK(volume.Close(fd) == 0);
#endif
    STRATA_CHECK(volume.Mkdir("/pending") == 0 && Pending(volume) == 1);
    STRATA_CHECK(volume.Batch([](Volume& batch) {
        STRATA_CHECK(batch.Mkdir("/aborted") == 0);
        return -1;
    }) < 0);
    Version info;
    STRATA_CHECK(volume.Stat("/aborted", info) < 0 && errno == ENOENT && Pending(volume) == 1);
    STRATA_CHECK(volume.TriggerMaintenance() == 0 && volume.WaitForMaintenance() == 0);
    STRATA_CHECK(!Pending(volume) && volume.VerifyStorage() == 0);
    STRATA_CHECK(volume.Mkdir("/shutdown") == 0 && Pending(volume) == 1);
    STRATA_CHECK(volume.Shutdown() == 0 && volume.CanExit());

    Volume reopened;
    Bytes  data;
    STRATA_CHECK(reopened.Attach(file, Settings()) == 0);
    STRATA_CHECK(reopened.ReadFile("/renamed", data) == 0 && data.size() == 3071);
    STRATA_CHECK(data[103] == 'b' && data[512] == 'e' && data[3070] == 'a');
    STRATA_CHECK(reopened.Stat("/before-fsync", info) == 0);
    STRATA_CHECK(reopened.Stat("/pending", info) == 0 && reopened.Stat("/shutdown", info) == 0);
    STRATA_CHECK(reopened.Shutdown() == 0);
}

/**
 * @brief Exercise repeated spill reuse, a missing payload and explicit barriers.
 * @param root Private directory for copies of an unsealed volume.
 */
void Pressure(const Path& root) {
    using namespace XOS::Strata::Detail;
    auto options             = Settings();
    options.log_wal_         = false;
    options.writeback_bytes_ = 8192;
    const auto file          = root / "pressure";
    for (const auto limit : {-1LL, (1LL << 30) + 1}) {
        Volume invalid;
        options.spill_wal_bytes_ = limit;
        STRATA_CHECK(invalid.Attach(file, options) < 0 && errno == EINVAL);
    }
    options.spill_wal_bytes_ = 32768;
    const char* paths[]      = {"/first", "/second"};
    auto        pattern      = [](int version, int index) {
        return std::vector<unsigned char>(
            4096, static_cast<unsigned char>(version * 2 + index + 1));
    };
    Volume volume;
    STRATA_CHECK(volume.Attach(file, options) == 0);
    int handles[2];
    for (int i = 0; i < 2; ++i) {
        handles[i]       = volume.Open(paths[i], O_CREAT | O_RDWR);
        const auto bytes = pattern(0, i);
        STRATA_CHECK(handles[i] >= 0 && volume.Write(handles[i], bytes.data(), 4096) == 4096);
    }
    std::int64_t base = 0;
    STRATA_CHECK(volume.CreateSnapshot(base, "base") == 0);
    auto verify = [&](const Path& path, int generation) {
        Volume reader;
        auto   readOptions           = options;
        readOptions.spill_wal_bytes_ = 0;
        STRATA_CHECK(reader.Attach(path, readOptions) == 0 && reader.VerifyStorage() == 0);
        std::vector<unsigned char> data;
        for (int i = 0; i < 2; ++i) {
            STRATA_CHECK(reader.ReadFile(paths[i], data) == 0 && data == pattern(generation, i));
            STRATA_CHECK(reader.PreadVersion(paths[i], base, data.data(), 4096, 0) == 4096);
            STRATA_CHECK(data == pattern(0, i));
        }
        STRATA_CHECK(reader.Shutdown() == 0);
    };

    Profile profile;
    current_profile = &profile;
    for (int generation = 1; generation <= 24; ++generation) {
        for (int i = 0; i < 2; ++i) {
            const auto bytes = pattern(generation, i);
            STRATA_CHECK(volume.Pwrite(handles[i], bytes.data(), 4096, 0) == 4096);
        }
        if (generation == 4) {
            /*
             * The first spill armed recovery. Damage the second group's
             * content while leaving the third footer and payload intact.
             */
            current_profile = nullptr;
#ifndef STRATA_NO_PERF
            STRATA_CHECK(profile.wal_appends_ == 2 && profile.syncs_ == 2);
#endif
            std::vector<unsigned char> image(std::filesystem::file_size(file));
            std::ifstream              stream(file, std::ios::binary);
            STRATA_CHECK(stream.read(reinterpret_cast<char*>(image.data()), image.size()).good());
            Number position = -1;
            for (std::size_t end = 3 * Metadata::kSector; end <= image.size() && end <= kStripe / 2;
                 end += Metadata::kSector) {
                const auto* marker = image.data() + end - Metadata::WalPayload::footer_;
                if (!std::memcmp(marker, "STRWAL01", 8)) {
                    position = InitialAddress(false, Metadata::Get(marker + 24, 8));
                    break;
                }
            }
            STRATA_CHECK(position >= 0 && position < static_cast<Number>(image.size()));
            image[position] ^= 1;
            const auto    torn = root / "torn-spill";
            std::ofstream copy(torn, std::ios::binary);
            copy.write(reinterpret_cast<const char*>(image.data()), image.size());
            copy.close();
            STRATA_CHECK(copy.good());
            verify(torn, 1);
            current_profile = &profile;
        }
        if (generation % 4 == 0) {
            current_profile = nullptr;
            const auto copy = root / ("unsealed-" + std::to_string(generation));
            STRATA_CHECK(std::filesystem::copy_file(file, copy));
            verify(copy, generation - 1);
            current_profile = &profile;
        }
    }
    current_profile = nullptr;
    STRATA_CHECK(volume.Fsync(handles[0]) == 0 && !Pending(volume));

    /*
     * Twenty-four groups must have used previously released ranges.
     * A pure append fallback would leave the full sequence in the arena.
     */
    Space space;
    STRATA_CHECK(volume.Usage(space) == 0 && space.content_end_ < 24 * 8192);
    for (int fd : handles) {
        STRATA_CHECK(volume.Close(fd) == 0);
    }
    STRATA_CHECK(volume.Compact() == 0 && volume.Shutdown() == 0);
    verify(file, 24);
}

#ifndef STRATA_NO_CACHE
/**
 * @brief Fill the image grant before the dirty-byte limit and reopen both publication states.
 * @param file Empty test volume.
 * @param multiple Fill the same grant with two writers instead of one growing stream.
 */
void ImagePressure(const Path& file, bool multiple) {
    constexpr std::size_t kPage   = 65536;
    constexpr std::size_t kGrant  = 6U << 20;
    auto                  options = Settings();
    options.log_wal_              = false;
    options.page_size_            = kPage;
    options.cache_bytes_          = kGrant;
    options.writeback_bytes_      = 8U << 20;
    options.spill_wal_bytes_      = 16U << 20;
    options.span_deduplication_   = false;

    /*
     * A separate expected image catches stale page addresses and accidental
     * reuse of a previously committed file. Disable timers for a precise cut.
     */
    Bytes        model(kGrant + kPage), result;
    std::mt19937 random(3667);
    std::generate(model.begin(), model.end(), [&] { return 1 + random() % 255; });
    const auto split = multiple ? 1U << 20 : 0U;
    Volume     writer;
    STRATA_CHECK(writer.Attach(file, options) == 0);
    const int stream = writer.Open("/stream", O_RDWR | O_CREAT);
    const int other  = writer.Open("/other", O_RDWR | O_CREAT);
    STRATA_CHECK(stream >= 0 && other >= 0 && writer.Flush() == 0);

    Detail::Profile profile;
    Detail::current_profile = &profile;
    if (split) {
        STRATA_CHECK(writer.Write(other, model.data(), split) == split);
    }
    for (std::size_t pos = split; pos < model.size(); pos += kPage) {
        STRATA_CHECK(writer.Write(stream, model.data() + pos, kPage) == kPage);
    }
    Detail::current_profile = nullptr;
    std::int64_t pending    = 0;
    STRATA_CHECK(writer.PendingBytes(pending) == 0 && pending == kPage);
#ifndef STRATA_NO_PERF
    STRATA_CHECK(profile.syncs_ == 0);
#endif

    /*
     * The first large private checkpoint cannot replace the durable root.
     * A separate reader must still see both empty files before publication.
     */
    const Path cut = file.string() + ".cut";
    STRATA_CHECK(std::filesystem::copy_file(file, cut));
    Volume previous;
    STRATA_CHECK(previous.Attach(cut, options) == 0 && previous.VerifyStorage() == 0);
    STRATA_CHECK(previous.ReadFile("/stream", result) == 0 && result.empty());
    STRATA_CHECK(previous.ReadFile("/other", result) == 0 && result.empty());
    STRATA_CHECK(previous.Shutdown() == 0);

    /*
     * Read across the spill before flushing. Reopen a copy taken immediately
     * after Fsync so that shutdown cannot hide an incomplete publication.
     */
    result.resize(2 * kPage);
    STRATA_CHECK(
        writer.Pread(stream, result.data(), result.size(), kGrant - split - kPage) == 2 * kPage);
    STRATA_CHECK(std::equal(result.begin(), result.end(), model.end() - 2 * kPage));
    STRATA_CHECK(writer.Fsync(stream) == 0 && writer.PendingBytes(pending) == 0 && !pending);
    const Path sealed = file.string() + ".sealed";
    STRATA_CHECK(std::filesystem::copy_file(file, sealed));
    STRATA_CHECK(writer.Close(stream) == 0 && writer.Close(other) == 0 && writer.Shutdown() == 0);

    Volume reader;
    STRATA_CHECK(reader.Attach(sealed, options) == 0 && reader.VerifyStorage() == 0);
    STRATA_CHECK(reader.ReadFile("/other", result) == 0 && result.size() == split);
    STRATA_CHECK(std::equal(result.begin(), result.end(), model.begin()));
    STRATA_CHECK(reader.ReadFile("/stream", result) == 0 && result.size() == model.size() - split);
    STRATA_CHECK(std::equal(result.begin(), result.end(), model.begin() + split));
    STRATA_CHECK(reader.Shutdown() == 0);
}
#endif

/**
 * @brief Cross the pressure boundary with a failed flush or a background timer.
 * @param file Fresh test-only volume.
 * @param timed Wait for the worker instead of injecting a retryable capacity error.
 */
void SpillBoundary(const Path& file, bool timed) {
    auto options                   = Settings();
    options.log_wal_               = false;
    options.writeback_bytes_       = 8192;
    options.writeback_interval_ms_ = timed ? 250 : 0;
    Volume writer;
    STRATA_CHECK(writer.Attach(file, options) == 0);
    const char* paths[]   = {"/left", "/right"};
    const int   handles[] = {
        writer.Open(paths[0], O_RDWR | O_CREAT), writer.Open(paths[1], O_RDWR | O_CREAT)};
    STRATA_CHECK(handles[0] >= 0 && handles[1] >= 0 && writer.Flush() == 0);
    for (int i = 0; i < 6; ++i) {
        Bytes block(4096, static_cast<unsigned char>(1 + i));
        STRATA_CHECK(writer.Pwrite(handles[i % 2], block.data(), block.size(), 0) == 4096);
    }

    /*
     * Inspect memory without draining it. The latest completed WAL group
     * is still needed if the third publication runs out of space.
     */
    std::int64_t pending = 0;
    STRATA_CHECK(writer.PendingBytes(pending) == 0 && pending == 8192);
    if (timed) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (pending && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            STRATA_CHECK(writer.PendingBytes(pending) == 0);
        }
        STRATA_CHECK(!pending);
    } else {
        STRATA_CHECK(writer.SetCapacity(std::filesystem::file_size(file)) == 0);
        STRATA_CHECK(writer.Flush() < 0 && errno == ENOSPC);
        STRATA_CHECK(writer.PendingBytes(pending) == 0 && pending == 8192);
        STRATA_CHECK(writer.SetCapacity(0) == 0 && writer.Flush() == 0);
    }
    STRATA_CHECK(!Pending(writer) && writer.VerifyStorage() == 0);
    STRATA_CHECK(writer.Shutdown() == 0);

    /*
     * A fresh connection must observe both final pages after either route.
     */
    Volume reader;
    Bytes  data;
    STRATA_CHECK(reader.Attach(file, options) == 0 && reader.VerifyStorage() == 0);
    for (int i = 0; i < 2; ++i) {
        STRATA_CHECK(reader.ReadFile(paths[i], data) == 0 && data == Bytes(4096, 5 + i));
    }
    STRATA_CHECK(reader.Shutdown() == 0);
}

/**
 * @brief Force timer, byte-budget and checkpoint publication plus retryable ENOSPC.
 * @param file Private test volume.
 */
void Limits(const Path& file) {
    auto options             = Settings();
    options.writeback_bytes_ = 4096;
    Volume volume;
    STRATA_CHECK(volume.Attach(file, options) == 0);
    auto  fd = volume.Open("/data", O_RDWR | O_CREAT);
    Bytes data(4096, 'v');
    STRATA_CHECK(fd >= 0 && volume.Write(fd, data.data(), 4096) == 4096 && Pending(volume) == 2);
    data[8] = 'w';
    STRATA_CHECK(volume.Write(fd, data.data(), 4096) == 4096 && Pending(volume) == 0);
    STRATA_CHECK(volume.SetCapacity(std::filesystem::file_size(file)) == 0);
    STRATA_CHECK(volume.Mkdir("/keep") == 0);
    STRATA_CHECK(volume.Write(fd, "X", 1) < 0 && errno == ENOSPC && Pending(volume) == 1);
    STRATA_CHECK(volume.SetCapacity(0) == 0 && volume.Write(fd, "Y", 1) == 1);
    STRATA_CHECK(volume.Shutdown() == 0);

    options.metadata_checkpoint_bytes_ = 8192;
    Volume checkpoint;
    STRATA_CHECK(checkpoint.Attach(file, options) == 0);
    Version info;
    STRATA_CHECK(checkpoint.Stat("/keep", info) == 0);
    STRATA_CHECK(
        checkpoint.ReadFile("/data", data) == 0 && data.size() == 8193 && data.back() == 'Y');
    for (int i = 0; i < 12; ++i) {
        STRATA_CHECK(checkpoint.Mkdir("/d" + std::to_string(i)) == 0 && Pending(checkpoint) <= 1);
    }
    STRATA_CHECK(
        checkpoint.Reclaim() == 0 && Pending(checkpoint) == 0 && checkpoint.Shutdown() == 0);

    options                        = Settings();
    options.writeback_interval_ms_ = 100;
    Volume timed;
    STRATA_CHECK(timed.Attach(file, options) == 0 && timed.Mkdir("/timer") == 0);
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (Pending(timed)) {
        STRATA_CHECK(std::chrono::steady_clock::now() < until);
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    STRATA_CHECK(timed.VerifyStorage() == 0 && timed.Shutdown() == 0);
}

/**
 * @brief Reject old generations even when the original metadata and footer CRCs match.
 * @param file Isolated metadata-only store.
 */
void Epochs(const Path& file) {
    using namespace XOS::Strata::Detail;
    const auto path     = file.string();
    const auto settings = Settings();
    int        fresh    = 0;
    Database   db;
    STRATA_CHECK(db.Open(path.c_str(), RegisterContainer(), settings, fresh) && fresh);
    db.Put("stable", "value");
    STRATA_CHECK(db.End(true) == SQLITE_OK && db.Begin(true) == SQLITE_OK);

    /*
     * Force exactly one extra marker frame after a nearly full sector.
     * An interruption before that frame cannot publish any of this value.
     */
    const auto        stable = std::filesystem::file_size(file);
    const std::string value(4075, 'x');
    db.Put("missing", value);
    STRATA_CHECK(db.End(true, true) == SQLITE_OK && db.PendingWal());
    db.Close();
    STRATA_CHECK(std::filesystem::file_size(file) == stable + 8192);
    std::array<char, 4096> old{};
    {
        std::ifstream stream(file, std::ios::binary);
        stream.seekg(stable + 4096);
        STRATA_CHECK(stream.read(old.data(), old.size()).good());
    }
    std::filesystem::resize_file(file, stable + 4096);
    STRATA_CHECK(db.Open(path.c_str(), RegisterContainer(), settings, fresh) && !fresh);
    Row row;
    STRATA_CHECK(!db.Read("missing", row) && !db.error_);
    db.Close();

    /*
     * Restore the valid but stale final frame after the interrupted generation
     * was retired. A checksum without an epoch check would resurrect the key.
     */
    {
        std::ofstream stream(file, std::ios::binary | std::ios::app);
        stream.write(old.data(), old.size());
        stream.close();
        STRATA_CHECK(stream.good());
    }
    STRATA_CHECK(db.Open(path.c_str(), RegisterContainer(), settings, fresh) && !fresh);
    STRATA_CHECK(!db.Read("missing", row) && !db.error_);
    STRATA_CHECK(db.End(true) == SQLITE_OK && db.Begin(true) == SQLITE_OK);
    db.Put("present", value);
    STRATA_CHECK(db.End(true, true) == SQLITE_OK && db.Begin(true) == SQLITE_OK);
    for (int i = 0; i < 40; ++i) {
        db.Put(Data(Table::CONFIG, i), value);
    }
    STRATA_CHECK(db.End(true, true) == SQLITE_OK && db.PendingWal());

    /*
     * Spill a later tentative tree, then abort it. Both prior WAL transactions
     * must survive local undo and a restart with a multi-frame final transaction.
     */
    STRATA_CHECK(db.Begin(true) == SQLITE_OK);
    for (int i = 0; i < 6600; ++i) {
        db.Put(Data(Table::REVOKE, i), value);
    }
    STRATA_CHECK(!db.error_ && db.End(false) == SQLITE_OK && db.PendingWal());
    STRATA_CHECK(db.Read("present", row) && row.Value() == value);
    STRATA_CHECK(!db.Read(Data(Table::REVOKE, 1), row) && !db.error_);
    db.Close();

    STRATA_CHECK(db.Open(path.c_str(), RegisterContainer(), settings, fresh) && !fresh);
    STRATA_CHECK(db.Read("present", row) && row.Value() == value);
    STRATA_CHECK(!db.Read("missing", row) && !db.error_ && !db.PendingWal());
    for (int i = 0; i < 40; ++i) {
        STRATA_CHECK(db.Read(Data(Table::CONFIG, i), row) && row.Value() == value);
    }
    STRATA_CHECK(!db.Read(Data(Table::REVOKE, 1), row) && !db.error_);
    STRATA_CHECK(db.End(true) == SQLITE_OK);
}

/**
 * @brief Keep a replayable WAL prefix intact across private merges, undo and restart.
 * @param root Isolated directory for independent replay and barrier outcomes.
 */
void PrivateRoots(const Path& root) {
    using namespace XOS::Strata::Detail;
    for (int outcome = 0; outcome < 4; ++outcome) {
        const auto path    = (root / ("private-" + std::to_string(outcome))).string();
        auto       options = Settings();
        options.log_wal_   = false;
        options.metadata_checkpoint_bytes_ = 32768;
        options.packed_log_                = outcome % 2 == 0;
        Database db;
        int      fresh = 0;
        STRATA_CHECK(db.Open(path.c_str(), RegisterContainer(), options, fresh) && fresh);
        db.ArmBranches(true);
        db.Put("stable", "anchor");
        STRATA_CHECK(db.End(true) == SQLITE_OK);
        constexpr Number  kWidth  = 4096;
        constexpr Number  kBudget = 5 * kWidth;
        const std::string value(3971, 'p');
        auto              append = [&](int step, int keys) {
            STRATA_CHECK(db.Begin(true, kBudget) == SQLITE_OK);
            Bytes data(kWidth, static_cast<unsigned char>(step + 10));
            STRATA_CHECK(
                Backing(db).Transfer(false, true, data.data(), kWidth, step * kWidth) == SQLITE_OK);
            db.Put("head", Data(step));
            for (int i = 0; i < keys; ++i) {
                db.Put(Data(Table::CONFIG, step, i), value);
            }
            STRATA_CHECK(!db.error_ && db.End(true, true, true) == SQLITE_OK);
        };
        append(0, 0);
        STRATA_CHECK(db.PendingWal() && !db.PrivateCheckpoint());
        append(1, 16);
        append(2, 16);
        append(3, 0);
        STRATA_CHECK(db.PendingWal() && db.PrivateCheckpoint());

        /*
         * Force an arena spill. Undo must restore the private tree and its
         * unmarked journal without losing the original on-disk WAL prefix.
         */
        STRATA_CHECK(db.Begin(true) == SQLITE_OK);
        for (int i = 0; i < 6700; ++i) {
            db.Put(Data(Table::REVOKE, i), value);
        }
        STRATA_CHECK(!db.error_ && db.End(false) == SQLITE_OK && db.PrivateCheckpoint());
        Row row;
        STRATA_CHECK(db.Read("head", row) && row.Int() == 3);
        STRATA_CHECK(!db.Read(Data(Table::REVOKE, 1), row) && !db.error_);
        int expected = 0;
        if (outcome == 1) {
            STRATA_CHECK(db.Seal() == SQLITE_OK);
            expected = 3;
        } else if (outcome == 2) {
            append(4, 16);
            STRATA_CHECK(db.PrivateCheckpoint());
            append(5, 16);
            expected = 5;
        } else if (outcome == 3) {
            STRATA_CHECK(db.Begin(true) == SQLITE_OK);
            db.Put("head", Data(4));
            STRATA_CHECK(db.End(true) == SQLITE_OK);
            expected = 4;
        }
        STRATA_CHECK(db.PendingWal() == !expected && db.PrivateCheckpoint() == !expected);
        db.Close();
        STRATA_CHECK(db.Open(path.c_str(), RegisterContainer(), options, fresh) && !fresh);
        STRATA_CHECK(!db.PendingWal() && !db.PrivateCheckpoint());
        STRATA_CHECK(db.Read("stable", row) && row.Value() == "anchor");
        STRATA_CHECK(db.Read("head", row) && row.Int() == expected);
        for (int step : {1, 2, 4, 5}) {
            const bool kept = step < 3 ? expected != 0 : expected == 5;
            for (int i = 0; i < 16; ++i) {
                STRATA_CHECK(db.Read(Data(Table::CONFIG, step, i), row) == kept);
                STRATA_CHECK(!db.error_ && (!kept || row.Value() == value));
            }
        }
        for (int i = 0; i <= (outcome == 3 ? 3 : expected); ++i) {
            Bytes data(kWidth);
            STRATA_CHECK(
                Backing(db).Transfer(false, false, data.data(), kWidth, i * kWidth) == SQLITE_OK);
            STRATA_CHECK(data == Bytes(kWidth, static_cast<unsigned char>(i + 10)));
        }
        STRATA_CHECK(db.End(true) == SQLITE_OK);
    }
}

/**
 * @brief Inject failure on either group barrier without modifying the process VFS.
 * @param file Private metadata store.
 */
void Barriers(const Path& file) {
    using namespace XOS::Strata::Detail;
    int        fresh = 0;
    Database   db;
    const auto path = file.string();
    STRATA_CHECK(db.Open(path.c_str(), RegisterContainer(), Settings(), fresh) && fresh);
    db.Put("stable", "anchor");
    STRATA_CHECK(db.End(true) == SQLITE_OK);
    for (int failure : {1, 2}) {
        STRATA_CHECK(db.Begin(true) == SQLITE_OK);
        db.Put("next", Data(failure));
        STRATA_CHECK(db.End(true, true) == SQLITE_OK && db.PendingWal());
        auto*                        host     = Backing(db).host_;
        const auto*                  original = host->pMethods;
        auto                         hooks    = *original;
        static decltype(hooks.xSync) sync     = nullptr;
        static int                   left     = 0;
        sync                                  = original->xSync;
        left                                  = failure;
        hooks.xSync                           = [](sqlite3_file* f, int mode) {
            return --left ? sync(f, mode) : SQLITE_IOERR_FSYNC;
        };
        host->pMethods = &hooks;
        STRATA_CHECK(db.Seal() == SQLITE_IOERR_FSYNC && left == 0);
        host->pMethods = original;

        /*
         * A subsequent successful host sync cannot clear a previous error.
         * Both a second barrier and a new write must require a fresh open.
         */
        STRATA_CHECK(db.Seal() == SQLITE_IOERR_FSYNC && db.Begin(true) == SQLITE_IOERR_FSYNC);
        db.Close();

        STRATA_CHECK(db.Open(path.c_str(), RegisterContainer(), Settings(), fresh) && !fresh);
        Row row;
        STRATA_CHECK(db.Read("stable", row) && row.Value() == "anchor");
        STRATA_CHECK(db.Read("next", row) && row.Int() == failure);
        STRATA_CHECK(db.End(true) == SQLITE_OK && !db.PendingWal());
    }
}

/**
 * @brief Reject damaged committed data without treating it as a disposable WAL tail.
 * @param root Temporary directory containing independent, deliberately corrupted copies.
 */
void StableDamage(const Path& root) {
    using namespace XOS::Strata::Detail;
    const auto source = root / "sealed";
    Volume     writer;
    STRATA_CHECK(writer.Attach(source, Settings()) == 0);
    const int   fd = writer.Open("/record", O_CREAT | O_RDWR);
    const Bytes input(4096, 'q');
    STRATA_CHECK(fd >= 0 && writer.Write(fd, input.data(), input.size()) == 4096);
    STRATA_CHECK(writer.Flush() == 0 && writer.Shutdown() == 0);

    for (bool metadata : {true, false}) {
        const auto file = root / (metadata ? "bad-metadata" : "bad-data");
        STRATA_CHECK(std::filesystem::copy_file(source, file));
        std::fstream output(file, std::ios::in | std::ios::out | std::ios::binary);
        const auto   offset = InitialAddress(metadata, metadata ? Metadata::kSector + 32 : 512);
        output.seekg(offset);
        int byte = output.get();
        STRATA_CHECK(byte >= 0);
        output.seekp(offset);
        output.put(static_cast<char>(byte ^ 1));
        output.close();
        STRATA_CHECK(output.good());

        Volume reader;
        if (metadata) {
            STRATA_CHECK(reader.Attach(file, Settings()) < 0 && errno == EIO);
        } else {
            /*
             * Stable payloads are checked on access. A normal open intentionally
             * avoids scanning all content in a large volume.
             */
            Bytes data;
            STRATA_CHECK(reader.Attach(file, Settings()) == 0);
            STRATA_CHECK(reader.ReadFile("/record", data) < 0 && errno == EIO);
            STRATA_CHECK(reader.VerifyStorage() < 0 && errno == EIO);
        }
    }
}

/**
 * @brief Reject a torn cross-segment overwrite and all later references to its new pages.
 * @param root Isolated test directory.
 */
void Stripes(const Path& root) {
    using namespace XOS::Strata::Detail;
    constexpr Number kPage   = 65536;
    constexpr Number kEnd    = 16LL << 20;
    constexpr Number kPrefix = kStripe / 2 - kPage;
    constexpr Number kOffset = kEnd - kPrefix;
    const auto       source  = root / "stripes";
    auto             options = Settings();
    options.page_size_       = kPage;
    options.cache_bytes_     = 0;
    Volume writer;
    STRATA_CHECK(writer.Attach(source, options) == 0);
    const auto fd = writer.Open("/before", O_CREAT | O_RDWR);
    Bytes      base(kPrefix);
    for (Number i = 0; i < kPrefix; i += kPage) {
        std::fill_n(base.begin() + i, kPage, static_cast<unsigned char>(1 + i / kPage));
    }
    STRATA_CHECK(fd >= 0 && writer.Pwrite(fd, base.data(), base.size(), kOffset) == kPrefix);
#ifndef STRATA_NO_HISTORY
    Number snapshot = 0;
    STRATA_CHECK(writer.CreateSnapshot(snapshot, "stable") == 0);
#endif
    STRATA_CHECK(writer.Flush() == 0);
    Bytes patch(2 * kPage, 'x');
    std::fill_n(patch.begin() + kPage, kPage, 'y');
    STRATA_CHECK(writer.Pwrite(fd, patch.data(), patch.size(), kEnd - kPage) == 2 * kPage);

    /*
     * The second transaction deduplicates both pages. Its own content range
     * is empty, so skipping the first transaction would leave dangling links.
     */
    STRATA_CHECK(writer.Pwrite(fd, patch.data(), patch.size(), kEnd + kPage) == 2 * kPage);
    STRATA_CHECK(writer.Close(fd) == 0 && writer.Rename("/before", "/after") == 0);
    Space space;
    STRATA_CHECK(writer.Usage(space) == 0 && space.wal_transactions_ == 3);
    STRATA_CHECK(space.content_end_ == kPrefix + 2 * kPage);
    Bytes expected = base;
    expected.resize(kPrefix - kPage);
    expected.insert(expected.end(), patch.begin(), patch.end());
    expected.insert(expected.end(), patch.begin(), patch.end());

    /*
     * Keep all metadata intact. Drop one physical stripe, restore stale bytes,
     * truncate the last page, or leave the entire image intact as a control.
     */
    const auto first  = InitialAddress(false, kPrefix);
    const auto second = InitialAddress(false, kPrefix + kPage);
    STRATA_CHECK(second - first == kPage + Metadata::Layout::initial_);
    for (int fault = 0; fault <= 4; ++fault) {
        const auto file = root / ("stripe-" + std::to_string(fault));
        STRATA_CHECK(std::filesystem::copy_file(source, file));
        if (fault < 3) {
            std::fstream output(file, std::ios::in | std::ios::out | std::ios::binary);
            output.seekp(fault == 0 ? first : second);
            const Bytes stale(kPage, fault == 2 ? base.back() : 0);
            output.write(reinterpret_cast<const char*>(stale.data()), kPage);
            output.close();
            STRATA_CHECK(output.good());
        } else if (fault == 3) {
            std::filesystem::resize_file(file, second + kPage / 2);
        }

        Volume restored;
        STRATA_CHECK(restored.Attach(file, options) == 0 && restored.VerifyStorage() == 0);
        Version     info;
        const auto& wanted = fault == 4 ? expected : base;
        const auto  name   = fault == 4 ? "/after" : "/before";
        STRATA_CHECK(restored.Stat(fault == 4 ? "/before" : "/after", info) < 0 && errno == ENOENT);
        STRATA_CHECK(
            restored.Stat(name, info) == 0 && info.size_ == kOffset + Number(wanted.size()));
        const auto reader = restored.Open(name, O_RDONLY);
        Bytes      data(wanted.size());
        STRATA_CHECK(
            reader >= 0 &&
            restored.Pread(reader, data.data(), data.size(), kOffset) == Number(wanted.size()) &&
            data == wanted);
        STRATA_CHECK(restored.Close(reader) == 0);
#ifndef STRATA_NO_HISTORY
        data.resize(base.size());
        STRATA_CHECK(
            restored.PreadVersion("/before", snapshot, data.data(), data.size(), kOffset) ==
                kPrefix &&
            data == base);
#endif
        STRATA_CHECK(restored.Compact() == 0 && restored.VerifyStorage() == 0);
        STRATA_CHECK(restored.Shutdown() == 0);
    }
    STRATA_CHECK(writer.Shutdown() == 0);
}

#ifdef STRATA_TEST_FORK
/**
 * @brief Generate the independent reference image for an acknowledged full write.
 * @param sequence Increasing positive write number.
 * @return Four distinct pages containing a checkable transaction number.
 */
Bytes Image(int sequence) {
    Bytes        bytes(16384);
    std::mt19937 random(sequence);
    std::generate(bytes.begin(), bytes.end(), [&] { return static_cast<unsigned char>(random()); });

    /*
     * Alternate incompressible writes with four independently compressible
     * pages. Each page carries a different prefix specific to this generation.
     */
    if (sequence % 2 == 0) {
        for (int page = 0; page < 4; ++page) {
            auto* start = bytes.data() + 4096 * page;
            std::fill_n(start + 32, 4096 - 32, static_cast<unsigned char>(page + 1));
        }
    }
    std::memcpy(bytes.data(), &sequence, sizeof(sequence));
    return bytes;
}

/**
 * @brief Require one exact generation, never a mixture of previously written pages.
 * @param bytes Complete image read from a recovered file or snapshot.
 * @return Verified generation number.
 */
int Generation(const Bytes& bytes) {
    int number = 0;
    STRATA_CHECK(bytes.size() == 16384);
    std::memcpy(&number, bytes.data(), sizeof(number));
    STRATA_CHECK(number > 0 && bytes == Image(number));
    return number;
}

/**
 * @brief Acknowledge each write over a pipe and interleave retention, maintenance and sync.
 * @param file Test-only writer path.
 * @param channel Descriptor inherited from the test parent.
 * @param trial Vary cache state, checkpoint frequency and compression.
 */
[[noreturn]] void Stream(const Path& file, int channel, int trial) {
    auto options                   = Settings();
    options.writeback_interval_ms_ = 10;
    options.retention_             = 3;
    if (trial & 1) {
        options.cache_bytes_ = 0;
    }
    if (trial & 2) {
        options.metadata_checkpoint_bytes_ = 32768;
    }
#ifndef STRATA_NO_COMPRESSION
    if (trial & 4) {
        options.compression_ = 1;
    }
#endif
    Volume volume;
    STRATA_CHECK(volume.Attach(file, options) == 0);
    const auto fd = volume.Open("/live", O_CREAT | O_RDWR);
    STRATA_CHECK(fd >= 0);
    for (int seq = 1; seq < 4096; ++seq) {
        auto data = Image(seq);
        STRATA_CHECK(volume.Pwrite(fd, data.data(), data.size(), 0) == 16384);
        STRATA_CHECK(write(channel, &seq, sizeof(seq)) == sizeof(seq));
#ifndef STRATA_NO_HISTORY
        if (!(seq % 8)) {
            std::int64_t version = 0;
            STRATA_CHECK(volume.CreateSnapshot(version, "checkpoint") == 0);
        }
#endif
        if (!(seq % 13)) {
            STRATA_CHECK(volume.TriggerMaintenance() == 0);
        }
    }
    std::_Exit(127);
}

/**
 * @brief Kill fresh writers at random offsets after observing acknowledged requests.
 * @param executable Absolute path to this test executable.
 * @param root Private test directory.
 * @param trials Number of independent kills.
 */
void Storm(const char* executable, const Path& root, int trials) {
    std::mt19937 random(8818);
    for (int trial = 1; trial <= trials; ++trial) {
        int channel[2];
        STRATA_CHECK(pipe(channel) == 0);
        auto       path   = root / "storm";
        const auto output = std::to_string(channel[1]);
        const auto seed   = std::to_string(trial);
        const auto child  = fork();
        STRATA_CHECK(child >= 0);
        if (!child) {
            close(channel[0]);
            execlp(
                executable,
                executable,
                "stream",
                path.c_str(),
                output.c_str(),
                seed.c_str(),
                static_cast<char*>(nullptr));
            std::_Exit(127);
        }
        STRATA_CHECK(close(channel[1]) == 0);
        const auto count = 1 + static_cast<int>(random() % 40);
        for (int i = 1; i <= count; ++i) {
            int acknowledged = 0;
            STRATA_CHECK(
                read(channel[0], &acknowledged, sizeof(i)) == sizeof(i) && acknowledged == i);
        }
        const auto delay = static_cast<int>(random() % 15000);
        std::this_thread::sleep_for(std::chrono::microseconds(delay));
        STRATA_CHECK(kill(child, SIGKILL) == 0);
        int status = 0;
        STRATA_CHECK(
            waitpid(child, &status, 0) == child && WIFSIGNALED(status) &&
            WTERMSIG(status) == SIGKILL);

        /*
         * The pipe may contain additional completed acknowledgements. Include all
         * of them in the lower bound, not just the last one observed before the kill.
         */
        int last = count, next = 0;
        for (;;) {
            const auto n = read(channel[0], &next, sizeof(next));
            if (!n) {
                break;
            }
            STRATA_CHECK(n == sizeof(next) && next == last + 1);
            last = next;
        }
        STRATA_CHECK(close(channel[0]) == 0);
        Volume restored;
        Bytes  data;
        auto   options = Settings();
        if (trial & 8) {
            options.mapped_read_bytes_ = 2LL << 20;
        }
        STRATA_CHECK(restored.Attach(path, options) == 0 && restored.VerifyStorage() == 0);
        STRATA_CHECK(restored.ReadFile("/live", data) == 0);
        const int live = Generation(data);
        STRATA_CHECK(live == last || live == last + 1);
#ifndef STRATA_NO_HISTORY
        std::vector<Snapshot> snapshots;
        STRATA_CHECK(restored.Snapshots(snapshots) == 0 && snapshots.size() <= 3);
        int previous = live + 1;
        for (const auto& snapshot : snapshots) {
            STRATA_CHECK(
                restored.PreadVersion("/live", snapshot.version_, data.data(), data.size(), 0) ==
                16384);
            const int saved = Generation(data);
            STRATA_CHECK(saved % 8 == 0 && saved < previous && previous - saved <= 9);
            previous = saved;
        }
        STRATA_CHECK(snapshots.size() >= static_cast<unsigned>(std::min(3, (last - 1) / 8)));
#endif
        STRATA_CHECK(restored.TriggerMaintenance() == 0 && restored.WaitForMaintenance() == 0);
        STRATA_CHECK(restored.Shutdown() == 0);
        Volume again;
        STRATA_CHECK(again.Attach(path, Settings()) == 0 && again.ReadFile("/live", data) == 0);
        STRATA_CHECK(
            Generation(data) == live && again.VerifyStorage() == 0 && again.Shutdown() == 0);
        STRATA_CHECK(std::filesystem::remove(path));
        std::printf("storm %d %d %d %d\n", trial, delay, last, live);
        std::fflush(stdout);
    }
}

/**
 * @brief Check a durable prefix and an optional whole buffered edit after a forced exit.
 * @param file Private test volume.
 */
void DefaultRecovery(const Path& file) {
    const auto child = fork();
    STRATA_CHECK(child >= 0);
    if (!child) {
        Volume writer;
        STRATA_CHECK(writer.Attach(file) == 0);
        const int fd = writer.Open("/live", O_CREAT | O_RDWR);
        STRATA_CHECK(fd >= 0 && writer.Write(fd, "abc", 3) == 3);
        STRATA_CHECK(writer.Flush() == 0);
        STRATA_CHECK(writer.Pwrite(fd, "XYZ", 3, 1) == 3);
        std::array<char, 4> live{};
        STRATA_CHECK(writer.Pread(fd, live.data(), live.size(), 0) == 4);
        STRATA_CHECK(std::string_view(live.data(), live.size()) == "aXYZ");
        STRATA_CHECK(::kill(::getpid(), SIGKILL) == 0);
        std::_Exit(99);
    }
    int status = 0;
    STRATA_CHECK(
        waitpid(child, &status, 0) == child && WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL);
    Volume reader;
    Bytes  data;
    STRATA_CHECK(reader.Attach(file) == 0 && reader.ReadFile("/live", data) == 0);
    STRATA_CHECK(data == Bytes({'a', 'b', 'c'}) || data == Bytes({'a', 'X', 'Y', 'Z'}));
    STRATA_CHECK(reader.VerifyStorage() == 0 && reader.Shutdown() == 0);
    Volume again;
    Bytes  checked;
    STRATA_CHECK(again.Attach(file) == 0 && again.ReadFile("/live", checked) == 0);
    STRATA_CHECK(checked == data && again.VerifyStorage() == 0 && again.Shutdown() == 0);
}

/**
 * @brief Leave three overlapping, acknowledged transactions in the OS page cache.
 * @param file Path owned by the parent process.
 */
[[noreturn]] void Writer(const Path& file) {
    Volume volume;
    STRATA_CHECK(volume.Attach(file, Settings()) == 0);
    const auto fd = volume.Open("/live", O_CREAT | O_RDWR);
    Bytes      base(8192, 'a');
    STRATA_CHECK(fd >= 0 && volume.Write(fd, base.data(), base.size()) == 8192);
#ifndef STRATA_NO_HISTORY
    std::int64_t version = 0;
    STRATA_CHECK(volume.CreateSnapshot(version, "base") == 0 && version > 0);
#endif
    STRATA_CHECK(volume.Flush() == 0 && !Pending(volume));
    for (unsigned char byte : {'b', 'c', 'd'}) {
        Bytes patch(4096, byte);
        STRATA_CHECK(volume.Pwrite(fd, patch.data(), patch.size(), 0) == 4096);
        STRATA_CHECK(Pending(volume) == byte - 'a');
    }
    STRATA_CHECK(::kill(::getpid(), SIGKILL) == 0);
    std::_Exit(99);
}

/**
 * @brief Verify exact recovered contents and version switching across a second open.
 * @param file Copy of the killed writer's volume.
 * @param last Expected first page after accepting the longest valid transaction prefix.
 */
void Validate(const Path& file, unsigned char last) {
    auto options     = Settings();
    options.log_wal_ = false;
    Volume volume;
    Bytes  data, expected(8192, 'a');
    std::fill_n(expected.begin(), 4096, last);
    STRATA_CHECK(volume.Attach(file, options) == 0 && volume.VerifyStorage() == 0);
    STRATA_CHECK(volume.ReadFile("/live", data) == 0 && data == expected && !Pending(volume));
    STRATA_CHECK(volume.Shutdown() == 0);

    Volume next;
    STRATA_CHECK(next.Attach(file, Settings()) == 0 && next.ReadFile("/live", data) == 0);
    STRATA_CHECK(data == expected);
#ifndef STRATA_NO_HISTORY
    std::vector<Snapshot> snapshots;
    STRATA_CHECK(next.Snapshots(snapshots) == 0 && snapshots.size() == 1);
    const auto base = snapshots.front().version_;
    STRATA_CHECK(next.PreadVersion("/live", base, data.data(), data.size(), 0) == 8192);
    STRATA_CHECK(data == Bytes(8192, 'a'));
    if (last != 'a') {
        std::int64_t id = 0;
        STRATA_CHECK(next.CreateSnapshot(id, "recovered") == 0 && id != base);
        STRATA_CHECK(next.Truncate("/live", 0) == 0 && next.Unlink("/live") == 0);
        STRATA_CHECK(next.Rollback(base) == 0 && !Pending(next));
        STRATA_CHECK(next.ReadFile("/live", data) == 0 && data == Bytes(8192, 'a'));
        STRATA_CHECK(
            next.Rollback(id) == 0 && next.ReadFile("/live", data) == 0 && data == expected);
    }
#endif
    STRATA_CHECK(next.Reclaim() == 0 && next.VerifyStorage() == 0 && next.Shutdown() == 0);
}

/**
 * @brief Damage a transaction in a disposable image with all later records still present.
 * @param executable Test binary invoked in a fresh process.
 * @param root Isolated temporary directory.
 */
void Prefix(const char* executable, const Path& root) {
    using namespace XOS::Strata::Detail;
    const auto file  = root / "killed";
    const auto child = fork();
    STRATA_CHECK(child >= 0);
    if (!child) {
        execlp(executable, executable, "writer", file.c_str(), static_cast<char*>(nullptr));
        std::_Exit(127);
    }
    int status = 0;
    STRATA_CHECK(
        waitpid(child, &status, 0) == child && WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL);

    /*
     * Locate the last three markers in the first metadata stripe. A later
     * valid transaction must never be replayed through a missing predecessor.
     */
    Bytes         image(std::filesystem::file_size(file));
    std::ifstream stream(file, std::ios::binary);
    STRATA_CHECK(stream.read(reinterpret_cast<char*>(image.data()), image.size()).good());
    std::vector<std::size_t> markers;
    for (std::size_t end = 3 * Metadata::kSector; end <= image.size() && end <= 1048576;
         end += Metadata::kSector) {
        const auto pos = end - Metadata::WalPayload::footer_;
        if (!std::memcmp(image.data() + pos, "STRWAL01", 8)) {
            markers.push_back(pos);
        }
    }
    STRATA_CHECK(markers.size() >= 3);
    const auto target = root / "copy";
    for (int i = 0; i < 3; ++i) {
        const auto  marker  = markers[markers.size() - 3 + i];
        const auto* record  = image.data() + marker;
        const auto  frame   = InitialAddress(true, Metadata::Get(record + 16, 8));
        const auto  payload = InitialAddress(false, Metadata::Get(record + 24, 8));
        STRATA_CHECK(
            Metadata::Get(record + 32, 8) == 4096 &&
            payload + 4096 <= static_cast<Number>(image.size()));
        for (const auto offset :
             {frame + 10, Number(marker), Number(marker + 47), payload + 2047}) {
            image[offset] ^= 1;
            std::ofstream copy(target, std::ios::binary | std::ios::trunc);
            copy.write(reinterpret_cast<const char*>(image.data()), image.size());
            copy.close();
            STRATA_CHECK(copy.good());
            image[offset] ^= 1;
            Validate(target, static_cast<unsigned char>('a' + i));
        }
    }
    Validate(file, 'd');
}
#endif

}

/**
 * @brief Run strict and deferred WAL cases on private, freshly created files.
 * @param argc Argument count including an optional killed writer workload.
 * @param argv Test executable, mode and path.
 * @return Zero on complete verification.
 */
int main([[maybe_unused]] int argc, [[maybe_unused]] char** argv) {
#ifdef STRATA_TEST_FORK
    if (argc == 5 && std::string_view(argv[1]) == "stream") {
        Stream(argv[2], std::atoi(argv[3]), std::atoi(argv[4]));
    }
    if (argc == 3 && std::string_view(argv[1]) == "writer") {
        Writer(argv[2]);
    }
#endif
    auto root = std::filesystem::temp_directory_path() /
                ("strata-wal-" + std::to_string(std::random_device{}()));
    STRATA_CHECK(std::filesystem::create_directory(root));
#ifdef STRATA_TEST_FORK
    DefaultRecovery(root / "default-recovery");
#endif
#ifndef STRATA_NO_HISTORY
    MergePrefix(root);
#endif
    Pressure(root);
#ifndef STRATA_NO_CACHE
    ImagePressure(root / "image-stream", false);
    ImagePressure(root / "image-group", true);
#endif
    SpillBoundary(root / "timed-spill", true);
    SpillBoundary(root / "full-spill", false);
    Boundaries(root / "boundaries");
    Limits(root / "limits");
    Barriers(root / "barriers");
    PrivateRoots(root);
    Epochs(root / "epochs");
    StableDamage(root);
    Stripes(root);
#ifdef STRATA_TEST_FORK
    Prefix(argv[0], root);
    const int trials = argc == 2 ? std::atoi(argv[1]) : 4;
    STRATA_CHECK(trials > 0 && trials <= 10000);
    Storm(argv[0], root, trials);
#endif
    STRATA_CHECK(std::filesystem::remove_all(root) > 0);
    return 0;
}
