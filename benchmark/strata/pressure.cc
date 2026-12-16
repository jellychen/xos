/**
 * @file pressure.cc
 * @brief Exercise indexed writers, descriptor reuse and recoverable file-count spills.
 */

#include "backend.h"
#include "workspace-fixture.h"

#include "../../components/strata/fs/dev.doctor.h"
#include "../../components/strata/fs/profile.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <numeric>
#include <random>
#include <string_view>
#include <thread>

#ifdef STRATA_TEST_FORK
#include "receipt-io.h"
#include "../../components/strata/fs/database/storage.h"

#include <unistd.h>
#endif

namespace {

using namespace XOS::Strata;
using Path  = std::filesystem::path;
using Bytes = std::vector<unsigned char>;
using Id    = std::int64_t;

/**
 * @brief Leave one final writer after two complete, separately recoverable groups.
 */
constexpr int kSmallGroup = 67;

/**
 * @brief Force two private checkpoints and an ordered tail in a small fault fixture.
 */
constexpr int kCheckpointGroup = 37;

/**
 * @brief Preserve the original whole-group recovery test regardless of the current defaults.
 */
constexpr int kWideGroup = 4096;

/**
 * @brief Fail at the original assertion, including in an optimized child.
 * @param valid Expected condition.
 * @param line Call site.
 */
void Check(bool valid, int line) {
    if (!valid) {
        std::fprintf(stderr, "Pressure check failed at %d, errno %d\n", line, errno);
        std::abort();
    }
}

#define PRESSURE_CHECK(expr) Check((expr), __LINE__)

/**
 * @brief Use distinct short and long names to exercise path storage during vector growth.
 * @param index Zero-based file number.
 * @return Canonical path.
 */
std::string Name(int index) {
    return (index % 2 ? "/file-" : "/a-longer-name-with-the-same-prefix-") + std::to_string(index);
}

/**
 * @brief Generate the initial file or its replacement independently of the engine.
 * @param index File number.
 * @param changed True for the larger random replacement.
 * @return Expected bytes including embedded zeroes.
 */
Bytes Image(int index, bool changed) {
    std::mt19937 random(775 + index);
    Bytes        data(changed ? 4096 : 31);
    std::generate(data.begin(), data.end(), [&] { return static_cast<unsigned char>(random()); });
    data.front() = changed ? 0 : 255;
    return data;
}

/**
 * @brief Exercise the file limit while the byte limit still has ample space.
 * @param limit Number of files sharing one logical commit.
 * @return Reliable LOG options with explicit, reproducible group boundaries.
 */
Options Policy(int limit) {
    auto options                   = TestOptions();
    options.writeback_interval_ms_ = 0;
    options.gc_interval_ms_        = 0;
    options.writeback_files_       = limit;
    return options;
}

/**
 * @brief Create a retained snapshot and an independent branch pin before any pressure.
 * @param path Unused file in a private test directory.
 * @param limit Number of files per publication.
 * @param full Use independent full pages as the baseline for replacement tests.
 * @return Confirmed base version.
 */
Id Seed(const Path& path, int limit, bool full = false) {
    WorkspaceFixture session;
    Volume           volume;
    PRESSURE_CHECK(!std::filesystem::exists(path));
    PRESSURE_CHECK(session.Attach(volume, path, Policy(limit), true));
    for (int i = 0; i < (2 * limit + 1); ++i) {
        const auto fd   = volume.Open(Name(i), O_CREAT | O_RDWR);
        const auto data = Image(i, full);
        PRESSURE_CHECK(
            fd == i + 3 &&
            volume.Write(fd, data.data(), data.size()) == static_cast<Id>(data.size()));
    }
    Id base = 0;
    PRESSURE_CHECK(volume.Flush() == 0);
    PRESSURE_CHECK(volume.CreateSnapshot(base, "base") == 0 && base > 0);
    PRESSURE_CHECK(volume.ForkBranch("pinned") == 0);
    PRESSURE_CHECK(volume.Flush() == 0 && session.Detach(volume));
    return base;
}

/**
 * @brief Observe all timer turns without assisting them with a foreground barrier.
 * @param volume Session with a timed writeback worker.
 */
void WaitForWriteback(Volume& volume) {
    const auto stop    = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    Id         pending = 0;
    do {
        PRESSURE_CHECK(volume.PendingBytes(pending) == 0);
        if (!pending) {
            return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    } while (std::chrono::steady_clock::now() < stop);
    PRESSURE_CHECK(!pending);
}

/**
 * @brief Modify two full groups and one tail, without closing any handle to force a commit.
 * @param path Disposable copy of the seeded image.
 * @param limit Base group size.
 * @param interrupt Pause for the parent immediately after Flush succeeds.
 * @param prefix Expected sliced prefix, zero for the original whole-group test.
 * @param timed Permit only the background worker to materialize the three groups.
 */
void Spill(const Path& path, int limit, bool interrupt, int prefix = 0, bool timed = false) {
#ifdef STRATA_TEST_FORK
    if (interrupt) {
        ReceiptInstall(StrataVfs());
    }
#endif
    WorkspaceFixture session;
    Volume           volume;
    auto             options = Policy(limit);
    if (limit == kCheckpointGroup) {
        options.metadata_checkpoint_bytes_ = 4096;
    }
    if (timed) {
        options.writeback_files_       = 2 * limit + 1;
        options.writeback_slice_files_ = limit;
        options.writeback_interval_ms_ = 100;
    } else if (prefix) {
        options.writeback_files_       = 2 * limit;
        options.writeback_slice_files_ = limit;
    }
    PRESSURE_CHECK(session.Attach(volume, path, options, false));
    for (int i = 0; i < (2 * limit + 1); ++i) {
        PRESSURE_CHECK(volume.Open(Name(i), O_RDWR) == i + 3);
    }
    Detail::Profile profile;
    Detail::current_profile = &profile;
#ifdef STRATA_TEST_FORK
    if (interrupt) {
        ReceiptArm();
    }
#endif
    for (int i = 0; i < (2 * limit + 1); ++i) {
        /*
         * The first slot is rewritten after slot N+1 arrives. That slot
         * is in turn rewritten after N+2. Neither placeholder may survive.
         */
        const bool linked = prefix > limit;
        auto       data   = Image(i, true);
        if (linked && (!i || i == limit)) {
            data[0] ^= 255;
        }
        PRESSURE_CHECK(volume.Pwrite(i + 3, data.data(), data.size(), 0) == 4096);
        if (linked && (i == limit || i == limit + 1)) {
            const int  slot        = i == limit ? 0 : limit;
            const auto replacement = Image(slot, true);
            PRESSURE_CHECK(volume.Pwrite(slot + 3, replacement.data(), 4096, 0) == 4096);
        }
    }
    if (timed) {
        WaitForWriteback(volume);
#ifndef STRATA_NO_PERF
        /*
         * The profile belongs to the calling thread. Its commit counter
         * must stay at zero until the explicit acknowledgement below.
         */
        PRESSURE_CHECK(!profile.commits_);
#endif
    } else if (!TestOptions().log_wal_) {
        Id         pending   = 0;
        const auto remaining = prefix ? 2 * limit + 1 - prefix : 1;
        PRESSURE_CHECK(
            volume.PendingBytes(pending) == 0 && pending >= 4096 * remaining &&
            pending < 4096 * (remaining + 1));
#ifndef STRATA_NO_PERF
        /*
         * Large groups can force an ordered metadata checkpoint. The
         * small fixture must exercise an actual deferred WAL append.
         */
        PRESSURE_CHECK(profile.commits_ == (prefix ? 1 : 2));
        if (limit == kSmallGroup) {
            PRESSURE_CHECK(profile.wal_appends_ > 0);
        }
        if (limit == kCheckpointGroup) {
            PRESSURE_CHECK(
                profile.private_commits_ == 2 && !profile.wal_appends_ && !profile.syncs_);
        }
#endif
    }
    if (prefix || limit == kCheckpointGroup) {
        /*
         * Dirty and published paths must agree with the model even with
         * stale descriptor hints pointing into the relocated tail.
         */
        Bytes check(4096);
        for (int i = 0; i < 2 * limit + 1; ++i) {
            PRESSURE_CHECK(volume.Pread(i + 3, check.data(), 4096, 0) == 4096);
            PRESSURE_CHECK(check == Image(i, true));
        }
    }
    PRESSURE_CHECK(volume.Flush() == 0);
#ifdef STRATA_TEST_FORK
    if (interrupt) {
        ReceiptReport();
        for (;;) {
            pause();
        }
    }
#endif
    Detail::current_profile = nullptr;
    PRESSURE_CHECK(session.Detach(volume));
}

/**
 * @brief Require exact history and a live view consisting of whole groups in order.
 * @param path Copy to inspect using a new connection.
 * @param base Confirmed snapshot identifier.
 * @param limit Only full groups of this size may survive before the last file.
 * @param boundary Sole intermediate state in a sliced test, zero for whole groups.
 * @return Number of updated files in the recovered prefix.
 */
int Recover(const Path& path, Id base, int limit, int boundary = 0) {
    WorkspaceFixture session;
    Volume           volume;
    PRESSURE_CHECK(session.Attach(volume, path, TestOptions(), false));
    std::vector<Snapshot> versions;
    Branch                pinned;
    PRESSURE_CHECK(volume.Snapshots(versions) == 0 && versions.size() == 1);
    PRESSURE_CHECK(versions[0].version_ == base && versions[0].label_ == "base");
    PRESSURE_CHECK(volume.GetBranch("pinned", pinned) == 0 && pinned.head_ == base);
    std::vector<std::string> names, history;
    PRESSURE_CHECK(
        volume.Readdir("/", names) == 0 && names.size() == static_cast<std::size_t>(2 * limit + 1));
    PRESSURE_CHECK(volume.ReaddirVersion("/", base, history) == 0 && names == history);
    int   prefix = 0;
    Bytes bytes;
    for (int i = 0; i < (2 * limit + 1); ++i) {
        const auto old = Image(i, false);
        PRESSURE_CHECK(volume.ReadFileVersion(Name(i), base, bytes) == 0 && bytes == old);
        PRESSURE_CHECK(volume.ReadFile(Name(i), bytes) == 0);
        if (bytes != old) {
            PRESSURE_CHECK(prefix == i && bytes == Image(i, true));
            ++prefix;
        }
    }
    PRESSURE_CHECK(
        prefix == 0 || prefix == (2 * limit + 1) ||
        (boundary ? prefix == boundary : prefix == limit || prefix == 2 * limit));
    PRESSURE_CHECK(volume.VerifyStorage() == 0 && session.Detach(volume));
    return prefix;
}

/**
 * @brief Run the offline inspector after closing every live handle.
 * @param path Workspace or shared volume.
 */
void Inspect(const Path& path) {
    Dev::Doctor doctor;
    const auto  status = std::getenv("STRATA_TEST_WORKSPACES")
                             ? doctor.StartVolume(path, nullptr, nullptr)
                             : doctor.Start(path, nullptr, nullptr);
    PRESSURE_CHECK(status == Dev::Status::SUCCESS && doctor.Wait() == Dev::Status::SUCCESS);
}

/**
 * @brief Use two 128-slot spills followed by one explicit barrier.
 */
constexpr int kRewriteSlice = 128;
constexpr int kRewriteCount = 5 * kRewriteSlice + 1;

/**
 * @brief Make the first and last files in consecutive slices cross several boundaries.
 * @param op Zero-based operation number.
 * @return File to overwrite.
 */
int RewriteTarget(int op) {
    switch (op) {
    case 256:
    case 384:
    case 544: return 0;
    case 257:
    case 385:
    case 545: return 127;
    case 386: return 128;
    default:  return op;
    }
}

/**
 * @brief Encode the last accepted operation in the file, independent of engine revision IDs.
 * @param i Logical file number.
 * @param op Last operation or minus one for the seeded bytes.
 * @return Complete expected contents.
 */
Bytes RewriteImage(int i, int op) {
    auto bytes = Image(i, true);
    if (op >= 0) {
        bytes[0] = 1;
        bytes[1] = static_cast<unsigned char>(op);
        bytes[2] = static_cast<unsigned char>(op >> 8);
    }
    return bytes;
}

/**
 * @brief Read through stale aliases at every overwrite, then flush the remaining cohort.
 * @param path Seeded test volume.
 * @param interrupt Stop after the controller observes the confirmed flush.
 * @param closeWriter Force close-time coalescing after the second spill.
 */
void Rewrite(const Path& path, bool interrupt, bool closeWriter) {
#ifdef STRATA_TEST_FORK
    if (interrupt) {
        ReceiptInstall(StrataVfs());
    }
#endif
    WorkspaceFixture session;
    Volume           volume;
    auto             options       = Policy(4 * kRewriteSlice);
    options.writeback_slice_files_ = kRewriteSlice;
    PRESSURE_CHECK(session.Attach(volume, path, options, false));
    for (int i = 0; i < kRewriteCount; ++i) {
        PRESSURE_CHECK(volume.Open(Name(i), O_RDWR) == i + 3);
    }
    const int reader = volume.Open(Name(0), O_RDONLY);
    PRESSURE_CHECK(reader >= 0);
    Detail::Profile profile;
    Detail::current_profile = &profile;
#ifdef STRATA_TEST_FORK
    if (interrupt) {
        ReceiptArm();
    }
#endif
    Bytes            actual(4096);
    std::vector<int> latest(kRewriteCount, -1);
    for (int op = 0; op < kRewriteCount; ++op) {
        const int  i     = RewriteTarget(op);
        const auto bytes = RewriteImage(i, op);
        PRESSURE_CHECK(volume.Pwrite(i + 3, bytes.data(), bytes.size(), 0) == 4096);
        latest[i] = op;
        if (!i || op % kRewriteSlice == 0) {
            PRESSURE_CHECK(volume.Pread(reader, actual.data(), actual.size(), 0) == 4096);
            PRESSURE_CHECK(actual == RewriteImage(0, latest[0]));
        }
    }
#ifndef STRATA_NO_PERF
    if (profile.batches_ != 2 || profile.peak_batch_ != kRewriteSlice) {
        std::fprintf(
            stderr,
            "Rewrite batches %llu, maximum slots %llu\n",
            static_cast<unsigned long long>(profile.batches_),
            static_cast<unsigned long long>(profile.peak_batch_));
        PRESSURE_CHECK(false);
    }
#endif
    if (closeWriter) {
        PRESSURE_CHECK(volume.Close(3) == 0);
        PRESSURE_CHECK(volume.Open(Name(0), O_RDWR) == 3);
    }
    for (int i = 0; i < kRewriteCount; ++i) {
        PRESSURE_CHECK(volume.Pread(i + 3, actual.data(), actual.size(), 0) == 4096);
        PRESSURE_CHECK(actual == RewriteImage(i, latest[i]));
    }
    PRESSURE_CHECK(volume.Flush() == 0);
#ifdef STRATA_TEST_FORK
    if (interrupt) {
        ReceiptReport();
        for (;;) {
            pause();
        }
    }
#endif
    Detail::current_profile = nullptr;
    bool changed            = false;
    Id   baseline = 0, differences = 0;
    PRESSURE_CHECK(volume.GetVersionState(changed, baseline, differences) == 0 && changed);
    PRESSURE_CHECK(
        differences == std::count_if(latest.begin(), latest.end(), [](int op) { return op >= 0; }));
    PRESSURE_CHECK(session.Detach(volume));
}

/**
 * @brief Identify a complete prefix and verify every live and historical byte.
 * @param path Interrupted private copy.
 * @param base Confirmed baseline protected by the branch.
 * @return Exact number of operations represented in the recovered image.
 */
int RecoverRewrites(const Path& path, Id base) {
    WorkspaceFixture session;
    Volume           volume;
    PRESSURE_CHECK(session.Attach(volume, path, TestOptions(), false));
    std::vector<Snapshot> snapshots;
    Branch                pin;
    PRESSURE_CHECK(
        volume.Snapshots(snapshots) == 0 && snapshots.size() == 1 && snapshots[0].version_ == base);
    PRESSURE_CHECK(volume.GetBranch("pinned", pin) == 0 && pin.head_ == base);
    std::vector<std::string> entries;
    PRESSURE_CHECK(volume.Readdir("/", entries) == 0 && entries.size() == kRewriteCount);

    /*
     * These three sentinel files identify a candidate prefix. Replaying
     * exactly that prefix rejects every torn group and any future overwrite.
     */
    Bytes actual;
    int   prefix = 0;
    for (const auto i : {0, kRewriteSlice, kRewriteCount - 1}) {
        PRESSURE_CHECK(volume.ReadFile(Name(i), actual) == 0);
        if (actual != Image(i, true)) {
            prefix = i ? (i == kRewriteSlice ? 2 * kRewriteSlice : kRewriteCount) : kRewriteSlice;
        }
    }
    std::vector<int> latest(kRewriteCount, -1);
    for (int op = 0; op < prefix; ++op) {
        latest[RewriteTarget(op)] = op;
    }
    for (int i = 0; i < kRewriteCount; ++i) {
        PRESSURE_CHECK(
            volume.ReadFile(Name(i), actual) == 0 && actual == RewriteImage(i, latest[i]));
        PRESSURE_CHECK(
            volume.ReadFileVersion(Name(i), base, actual) == 0 && actual == Image(i, true));
    }
    bool changed  = false;
    Id   baseline = 0, differences = 0;
    PRESSURE_CHECK(volume.GetVersionState(changed, baseline, differences) == 0 && baseline == base);
    PRESSURE_CHECK(changed == (prefix != 0));
    PRESSURE_CHECK(
        differences == std::count_if(latest.begin(), latest.end(), [](int op) { return op >= 0; }));
    PRESSURE_CHECK(volume.VerifyStorage() == 0 && session.Detach(volume));
    return prefix;
}

/**
 * @brief Cross the path-index threshold in both directions while descriptors are reused.
 * @param path New physical volume.
 */
void Aliases(const Path& path) {
    WorkspaceFixture session;
    Volume           volume;
    auto             options       = TestOptions();
    options.writeback_interval_ms_ = 0;
    options.gc_interval_ms_        = 0;
    PRESSURE_CHECK(session.Attach(volume, path, options, true));
    constexpr int      kCount = 129;
    std::vector<int>   order(kCount), aliases(kCount), readers(kCount);
    std::vector<Bytes> expected(kCount);
    for (int i = 0; i < kCount; ++i) {
        PRESSURE_CHECK(volume.Open(Name(i), O_RDWR | O_CREAT) == i + 3);
    }
    for (int i = 0; i < kCount; ++i) {
        aliases[i] = volume.Open(Name(i), O_RDWR);
        readers[i] = volume.Open(Name(i), O_RDONLY);
        PRESSURE_CHECK(aliases[i] >= 3 && readers[i] >= 3);
    }

    /*
     * A cancelled batch must put back both the descriptor table and its
     * lowest-free hint, even after a hole and two successful opens.
     */
    const int next = 3 + 3 * kCount;
    PRESSURE_CHECK(volume.Batch([&](Volume& tx) {
        PRESSURE_CHECK(tx.Close(4) == 0);
        PRESSURE_CHECK(tx.Open(Name(0), O_RDONLY) == 4);
        PRESSURE_CHECK(tx.Open(Name(0), O_RDONLY) == next);
        return 1;
    }) < 0 && errno == ECANCELED);
    PRESSURE_CHECK(volume.Open(Name(0), O_RDONLY) == next && volume.Close(next) == 0);

    /*
     * Fill the table in a different order from descriptor allocation. Read
     * through independent aliases so a stale slot hint cannot hide bad links.
     */
    std::mt19937 random(6465);
    std::iota(order.begin(), order.end(), 0);
    std::shuffle(order.begin(), order.end(), random);
    for (int i : order) {
        expected[i] = Image(i, true);
        PRESSURE_CHECK(volume.Pwrite(i + 3, expected[i].data(), 4096, 0) == 4096);
    }
    Bytes read(4096);
    for (int i = 0; i < kCount; ++i) {
        const auto marker = static_cast<unsigned char>(i);
        PRESSURE_CHECK(volume.Pwrite(aliases[i], &marker, 1, i) == 1);
        expected[i][i] = marker;
        PRESSURE_CHECK(volume.Pwrite(readers[i], &marker, 1, i) < 0 && errno == EBADF);
        PRESSURE_CHECK(volume.Pread(readers[i], read.data(), read.size(), 0) == 4096);
        PRESSURE_CHECK(read == expected[i]);
    }
    std::shuffle(order.begin(), order.end(), random);
    for (int n = 0; n < kCount - 64; ++n) {
        const int i = order[n];
        PRESSURE_CHECK(volume.Close(i + 3) == 0);
        PRESSURE_CHECK(volume.Open(Name((i + 1) % kCount), O_RDONLY) == i + 3);
        PRESSURE_CHECK(volume.Pwrite(i + 3, "x", 1, 0) < 0 && errno == EBADF);
        const int j = order[n + 1];
        PRESSURE_CHECK(volume.Pread(readers[j], read.data(), read.size(), 0) == 4096);
        PRESSURE_CHECK(read == expected[j]);
    }
    for (int i : order) {
        expected[i][1] ^= 255;
        PRESSURE_CHECK(volume.Pwrite(aliases[i], &expected[i][1], 1, 1) == 1);
    }
    Id snapshot = 0;
    PRESSURE_CHECK(volume.CreateSnapshot(snapshot, "after") == 0 && snapshot > 0);
    PRESSURE_CHECK(volume.Flush() == 0 && session.Detach(volume));
    Volume reopened;
    PRESSURE_CHECK(session.Attach(reopened, path, options, false));
    for (int i : order) {
        PRESSURE_CHECK(reopened.ReadFile(Name(i), read) == 0 && read == expected[i]);
        PRESSURE_CHECK(
            reopened.ReadFileVersion(Name(i), snapshot, read) == 0 && read == expected[i]);
    }
    PRESSURE_CHECK(reopened.VerifyStorage() == 0 && session.Detach(reopened));
    Inspect(path);
}

/**
 * @brief Extend inline dirty coverage across a page with three writers and a relocating group.
 * @param path New test-only physical volume.
 * @param cache Enable whole-file images or force sparse fragments.
 */
void Promotion(const Path& path, bool cache) {
    WorkspaceFixture session;
    Volume           initial;
    auto             options = Policy(2 * kSmallGroup);
    options.page_size_       = 4096;
    if (!cache) {
        options.cache_bytes_ = 0;
    }
    PRESSURE_CHECK(session.Attach(initial, path, options, true));
    const auto before = Image(100, true);
    const auto made   = initial.Open("/promote", O_CREAT | O_RDWR);
    PRESSURE_CHECK(made >= 3 && initial.Write(made, before.data(), before.size()) == 4096);
    Id base = 0, full = 0, cleared = 0;
    PRESSURE_CHECK(initial.CreateSnapshot(base, "original") == 0);
    PRESSURE_CHECK(initial.Flush() == 0 && session.Detach(initial));

    Volume volume;
    PRESSURE_CHECK(session.Attach(volume, path, options, false));
    const int first  = volume.Open("/promote", O_RDWR);
    const int second = volume.Open("/promote", O_RDWR);
    const int third  = volume.Open("/promote", O_RDWR);
    const int reader = volume.Open("/promote", O_RDONLY);
    PRESSURE_CHECK(first >= 3 && second > first && third > second && reader > third);
    std::vector<int> others(kSmallGroup);
    for (int i = 0; i < kSmallGroup; ++i) {
        others[i] = volume.Open(Name(i), O_RDWR | O_CREAT);
        PRESSURE_CHECK(others[i] > reader);
    }
    PRESSURE_CHECK(volume.Flush() == 0);

    /*
     * Replace the entire cold image. The third descriptor needs auxiliary
     * storage even while the coverage still fits the first page.
     */
    auto expected = Image(101, true);
    PRESSURE_CHECK(volume.Pwrite(first, expected.data(), expected.size(), 0) == 4096);
    const auto patch = [&](int fd, int offset, int count, int seed) {
        const auto bytes = Image(seed, true);
        PRESSURE_CHECK(volume.Pwrite(fd, bytes.data(), count, offset) == count);
        if (offset + count > static_cast<int>(expected.size())) {
            expected.resize(offset + count);
        }
        std::copy_n(bytes.begin(), count, expected.begin() + offset);
        Bytes read(expected.size() + 1);
        PRESSURE_CHECK(
            volume.Pread(reader, read.data(), read.size(), 0) == static_cast<Id>(expected.size()));
        PRESSURE_CHECK(std::equal(expected.begin(), expected.end(), read.begin()));
    };
    patch(second, 7, 127, 102);
    patch(third, 133, 21, 103);
    patch(second, 4093, 4096, 104);
    for (int fd : others) {
        PRESSURE_CHECK(volume.Pwrite(fd, "x", 1, 0) == 1);
    }
    patch(third, 8188, 129, 105);
    patch(first, 4095, 3, 106);
    PRESSURE_CHECK(volume.Close(third) == 0);
    PRESSURE_CHECK(volume.CreateSnapshot(full, "promoted") == 0 && full > base);

    /*
     * Supersede a new dirty page, then reuse the first slot after a clear.
     * The previous fragments must not extend the new end of file.
     */
    const auto tail = Image(107, true);
    PRESSURE_CHECK(volume.Pwrite(first, tail.data(), tail.size(), 4096) == 4096);
    PRESSURE_CHECK(volume.Truncate("/promote", 0) == 0);
    unsigned char byte = 0;
    PRESSURE_CHECK(volume.Pread(reader, &byte, 1, 0) == 0);
    PRESSURE_CHECK(volume.Pwrite(second, tail.data(), 17, 0) == 17);
    PRESSURE_CHECK(volume.CreateSnapshot(cleared, "short") == 0 && cleared > full);
    PRESSURE_CHECK(volume.Flush() == 0 && session.Detach(volume));

    Volume      reopened;
    Bytes       actual;
    const Bytes shortened(tail.begin(), tail.begin() + 17);
    PRESSURE_CHECK(session.Attach(reopened, path, options, false));
    PRESSURE_CHECK(reopened.ReadFile("/promote", actual) == 0 && actual == shortened);
    PRESSURE_CHECK(reopened.ReadFileVersion("/promote", base, actual) == 0 && actual == before);
    PRESSURE_CHECK(reopened.ReadFileVersion("/promote", full, actual) == 0 && actual == expected);
    PRESSURE_CHECK(
        reopened.ReadFileVersion("/promote", cleared, actual) == 0 && actual == shortened);
    for (int i = 0; i < kSmallGroup; ++i) {
        PRESSURE_CHECK(
            reopened.ReadFileVersion(Name(i), full, actual) == 0 && actual == Bytes{'x'});
    }
    PRESSURE_CHECK(reopened.Rollback(full) == 0 && reopened.Flush() == 0);
    PRESSURE_CHECK(session.Detach(reopened));
    Volume restored;
    PRESSURE_CHECK(session.Attach(restored, path, options, false));
    PRESSURE_CHECK(restored.ReadFile("/promote", actual) == 0 && actual == expected);
    PRESSURE_CHECK(
        restored.ReadFileVersion("/promote", cleared, actual) == 0 && actual == shortened);
    PRESSURE_CHECK(restored.VerifyStorage() == 0 && session.Detach(restored));
    Inspect(path);
}

/**
 * @brief Check byte pressure, whole-group opt-out and a timer draining multiple slices.
 * @param path Fresh private volume.
 * @param slice Desired prefix size, zero to keep the entire group.
 * @param timed Use the background deadline instead of byte pressure.
 */
void Schedule(const Path& path, int slice, bool timed) {
    /*
     * Even sparse edits fit 80 slots including record charges. The 81st
     * payload alone exceeds the remaining byte budget in either cache mode.
     */
    constexpr int kCount           = 81;
    auto          options          = Policy(2 * kCount);
    options.writeback_slice_files_ = slice;
    if (timed) {
        options.writeback_interval_ms_ = 100;
    } else {
        options.writeback_bytes_ = (kCount - 1) * 4096 + 3000;
    }
    WorkspaceFixture session;
    Volume           volume;
    PRESSURE_CHECK(session.Attach(volume, path, options, true));
    for (int i = 0; i < kCount; ++i) {
        PRESSURE_CHECK(volume.Open(Name(i), O_CREAT | O_RDWR) == i + 3);
    }
    PRESSURE_CHECK(volume.Flush() == 0);
    for (int i = 0; i < kCount; ++i) {
        const auto data = Image(i, true);
        PRESSURE_CHECK(volume.Pwrite(i + 3, data.data(), 4096, 0) == 4096);
    }
    Id pending = 0;
    PRESSURE_CHECK(volume.PendingBytes(pending) == 0);
    if (timed) {
        /*
         * PendingBytes only observes the queue. No explicit barrier may
         * assist the timer until its final slice is independently visible.
         */
        WaitForWriteback(volume);
    } else {
        const auto left = slice ? kCount - slice : 1;
        PRESSURE_CHECK(pending >= left * 4096 && pending < (left + 1) * 4096);
    }

    /*
     * The snapshot must drain every remaining slice before the new root
     * becomes visible. Reopen so the original descriptor hints are gone.
     */
    Id snapshot = 0;
    PRESSURE_CHECK(volume.CreateSnapshot(snapshot, "all") == 0 && snapshot > 0);
    PRESSURE_CHECK(volume.PendingBytes(pending) == 0 && !pending);
    PRESSURE_CHECK(volume.Flush() == 0 && session.Detach(volume));
    Volume reopened;
    PRESSURE_CHECK(session.Attach(reopened, path, options, false));
    Bytes actual;
    for (int i = 0; i < kCount; ++i) {
        const auto expected = Image(i, true);
        PRESSURE_CHECK(reopened.ReadFile(Name(i), actual) == 0 && actual == expected);
        PRESSURE_CHECK(
            reopened.ReadFileVersion(Name(i), snapshot, actual) == 0 && actual == expected);
    }
    PRESSURE_CHECK(reopened.VerifyStorage() == 0 && session.Detach(reopened));
    Inspect(path);
}

/**
 * @brief Replace only bytes fully covered by the latest fragment in a reopened file.
 * @param path Fresh standalone or nested workspace.
 */
void Overwrite(const Path& path) {
    /*
     * A fresh connection cannot use the initial cached image. The first
     * edit must supply a sparse fragment and leave the old snapshot intact.
     */
    WorkspaceFixture session;
    Volume           initial;
    const auto       options  = Policy(kSmallGroup);
    const auto       original = Image(7, true);
    PRESSURE_CHECK(session.Attach(initial, path, options, true));
    const auto made = initial.Open("/range", O_CREAT | O_RDWR);
    PRESSURE_CHECK(made >= 3 && initial.Write(made, original.data(), 4096) == 4096);
    Id base = 0;
    PRESSURE_CHECK(initial.CreateSnapshot(base, "before") == 0 && initial.Flush() == 0);
    PRESSURE_CHECK(session.Detach(initial));

    Volume volume;
    PRESSURE_CHECK(session.Attach(volume, path, options, false));
    const auto writer = volume.Open("/range", O_RDWR);
    const auto alias  = volume.Open("/range", O_RDWR);
    PRESSURE_CHECK(writer >= 3 && alias > writer);
    auto       expected = original;
    Bytes      actual(4096);
    Id         charge = 0, next = 0;
    const auto patch = [&](int fd, int offset, int count, int seed) {
        const auto bytes = Image(seed, true);
        PRESSURE_CHECK(volume.Pwrite(fd, bytes.data(), count, offset) == count);
        std::copy_n(bytes.begin(), count, expected.begin() + offset);
        PRESSURE_CHECK(volume.Pread(alias, actual.data(), 4096, 0) == 4096 && actual == expected);
    };
    patch(writer, 128, 2048, 1);
    PRESSURE_CHECK(volume.PendingBytes(charge) == 0 && charge > 0);
    patch(alias, 128, 2048, 2);
    patch(writer, 176, 1025, 3);
    patch(alias, 2175, 1, 4);
    PRESSURE_CHECK(volume.PendingBytes(next) == 0 && next == charge);

    /*
     * Straddling the end requires a new record. A subsequent edit inside
     * the older range must win over the overlapping tail of that record.
     */
    patch(writer, 2175, 2, 5);
    PRESSURE_CHECK(volume.PendingBytes(next) == 0 && next > charge);
    patch(alias, 129, 2047, 6);
    PRESSURE_CHECK(volume.Fsync(alias) == 0 && session.Detach(volume));
    Volume reader;
    PRESSURE_CHECK(session.Attach(reader, path, options, false));
    PRESSURE_CHECK(reader.ReadFile("/range", actual) == 0 && actual == expected);
    PRESSURE_CHECK(reader.ReadFileVersion("/range", base, actual) == 0 && actual == original);
    PRESSURE_CHECK(reader.VerifyStorage() == 0 && session.Detach(reader));
    Inspect(path);
}

/**
 * @brief Reject a pressure-triggered prefix and replay it after releasing the capacity limit.
 * @param path Standalone volume whose host size can be used as its exact ceiling.
 */
void Retry(const Path& path) {
    /*
     * Create a confirmed empty tree and prevent even the first slice from
     * extending the content area. Disable encoding to force actual allocation.
     */
    constexpr int kLimit           = 2 * kSmallGroup;
    auto          options          = Policy(kLimit);
    options.compression_           = 0;
    options.writeback_slice_files_ = kSmallGroup;
    Volume volume;
    PRESSURE_CHECK(volume.Attach(path, options) == 0);
    for (int i = 0; i <= kLimit; ++i) {
        PRESSURE_CHECK(volume.Open(Name(i), O_CREAT | O_RDWR) == i + 3);
    }
    Id base = 0;
    PRESSURE_CHECK(volume.CreateSnapshot(base, "empty") == 0 && volume.Flush() == 0);
    PRESSURE_CHECK(volume.SetCapacity(std::filesystem::file_size(path)) == 0);
    for (int i = 0; i < kLimit; ++i) {
        const auto data = Image(i, true);
        PRESSURE_CHECK(volume.Pwrite(i + 3, data.data(), 4096, 0) == 4096);
    }

    /*
     * The rejected write must leave the tail file empty. Every byte in
     * both the failed prefix and the unattempted suffix remains readable.
     */
    Id         before = 0, after = 0;
    const auto tail = Image(kLimit, true);
    PRESSURE_CHECK(volume.PendingBytes(before) == 0 && before >= kLimit * 4096);
    PRESSURE_CHECK(volume.Pwrite(kLimit + 3, tail.data(), 4096, 0) < 0 && errno == ENOSPC);
    PRESSURE_CHECK(volume.PendingBytes(after) == 0 && after == before);
    Bytes actual(4096);
    PRESSURE_CHECK(volume.Pread(kLimit + 3, actual.data(), 4096, 0) == 0);
    for (int i = 0; i < kLimit; ++i) {
        PRESSURE_CHECK(volume.Pread(i + 3, actual.data(), 4096, 0) == 4096);
        PRESSURE_CHECK(actual == Image(i, true));
    }

    /*
     * Repeating the same request now publishes only the first slice.
     * A subsequent barrier must include the last accepted byte.
     */
    PRESSURE_CHECK(volume.SetCapacity(0) == 0);
    PRESSURE_CHECK(volume.Pwrite(kLimit + 3, tail.data(), 4096, 0) == 4096);
    PRESSURE_CHECK(
        volume.PendingBytes(after) == 0 && after >= (kSmallGroup + 1) * 4096 &&
        after < (kSmallGroup + 2) * 4096);
    PRESSURE_CHECK(volume.Fsync(kLimit + 3) == 0 && volume.Shutdown() == 0);
    Volume reader;
    PRESSURE_CHECK(reader.Attach(path, options) == 0);
    for (int i = 0; i <= kLimit; ++i) {
        PRESSURE_CHECK(reader.ReadFile(Name(i), actual) == 0 && actual == Image(i, true));
        PRESSURE_CHECK(reader.ReadFileVersion(Name(i), base, actual) == 0 && actual.empty());
    }
    PRESSURE_CHECK(reader.VerifyStorage() == 0 && reader.Shutdown() == 0);
    Inspect(path);
}

/**
 * @brief Cross multiple file limits on one fixed trace and verify both trees after rollback.
 * @param path New private test volume.
 * @param width Payload length in bytes for each independent file.
 * @param limit Maximum buffered files or zero for the public default.
 * @param slice Target prefix length, zero for a whole group or negative for the default.
 */
void Ceiling(const Path& path, int width, int limit, int slice) {
    using Clock  = std::chrono::steady_clock;
    auto options = TestOptions();
    if (limit) {
        options.writeback_files_ = limit;
    }
    if (slice >= 0) {
        options.writeback_slice_files_ = slice;
    }
    constexpr int    count = 32769;
    WorkspaceFixture session;
    Volume           volume;
    PRESSURE_CHECK(session.Attach(volume, path, options, true));

    /*
     * Create all names before measuring writes so open cost and the namespace
     * deadline cannot hide publication time. Descriptor allocation must be dense.
     */
    const auto start = Clock::now();
    PRESSURE_CHECK(volume.Batch([&](Volume& tx) {
        for (int i = 0; i < count; ++i) {
            PRESSURE_CHECK(tx.Open(Name(i), O_CREAT | O_RDWR) == i + 3);
        }
        return 0;
    }) == 0);
    Id base = 0, head = 0;
    PRESSURE_CHECK(volume.CreateSnapshot(base, "empty") == 0 && volume.Flush() == 0);

    /*
     * Use a deterministic byte stream with a distinct file prefix. The
     * verifier regenerates every byte from the file index after reopening.
     */
    const auto payload = [width](int index, Bytes& block) {
        auto state = static_cast<std::uint32_t>(index + 1);
        for (int i = 0; i < width; ++i) {
            state    = state * 1664525U + 1013904223U;
            block[i] = static_cast<unsigned char>(state >> 24);
        }
    };
    Bytes           block(width);
    const auto      ready = Clock::now();
    Detail::Profile profile;
    Detail::current_profile = &profile;
    double worst            = 0;
    int    slowest          = 0;
    for (int i = 0; i < count; ++i) {
        payload(i, block);
        const auto begin = Clock::now();
        PRESSURE_CHECK(volume.Pwrite(i + 3, block.data(), width, 0) == width);
        const auto elapsed =
            std::chrono::duration<double, std::milli>(Clock::now() - begin).count();
        if (elapsed > worst) {
            slowest = i + 1;
            worst   = elapsed;
        }
    }
    const auto submitted = Clock::now();
    const auto early     = profile.syncs_;
    PRESSURE_CHECK(volume.Flush() == 0);
    Detail::current_profile = nullptr;
    const auto flushed      = Clock::now();
    PRESSURE_CHECK(volume.CreateSnapshot(head, "full") == 0 && head > base);
    PRESSURE_CHECK(volume.Flush() == 0 && session.Detach(volume));

    /*
     * Select the empty tree while retaining the populated tree. Close again
     * before verifying so no transient descriptor or page cache can help.
     */
    Volume rollback;
    PRESSURE_CHECK(session.Attach(rollback, path, options, false));
    PRESSURE_CHECK(rollback.Rollback(base) == 0 && rollback.Flush() == 0);
    PRESSURE_CHECK(session.Detach(rollback));
    Volume reader;
    PRESSURE_CHECK(session.Attach(reader, path, options, false));
    std::vector<Snapshot> snapshots;
    PRESSURE_CHECK(reader.Snapshots(snapshots) == 0 && snapshots.size() == 2);
    PRESSURE_CHECK(snapshots[0].version_ == head && snapshots[1].version_ == base);
    Bytes actual;
    for (int i = 0; i < count; ++i) {
        const auto name = Name(i);
        payload(i, block);
        PRESSURE_CHECK(reader.ReadFile(name, actual) == 0 && actual.empty());
        PRESSURE_CHECK(reader.ReadFileVersion(name, base, actual) == 0 && actual.empty());
        PRESSURE_CHECK(reader.ReadFileVersion(name, head, actual) == 0 && actual == block);
    }
    PRESSURE_CHECK(reader.VerifyStorage() == 0 && session.Detach(reader));
    Inspect(path);
    using Millis = std::chrono::duration<double, std::milli>;
    std::printf(
        "limit,files,bytes,setup_ms,submit_ms,flush_ms,slowest_index,max_ms,early_syncs,total_"
        "syncs,"
        "commits,wal_appends,verified_bytes,slice\n");
    std::printf(
        "%lld,%d,%d,%.3f,%.3f,%.3f,%d,%.3f,%llu,%llu,%llu,%llu,%lld,%lld\n",
        static_cast<long long>(options.writeback_files_),
        count,
        width,
        Millis(ready - start).count(),
        Millis(submitted - ready).count(),
        Millis(flushed - submitted).count(),
        slowest,
        worst,
        static_cast<unsigned long long>(early),
        static_cast<unsigned long long>(profile.syncs_),
        static_cast<unsigned long long>(profile.commits_),
        static_cast<unsigned long long>(profile.wal_appends_),
        static_cast<long long>(count) * width,
        static_cast<long long>(options.writeback_slice_files_));
}

#ifdef STRATA_TEST_FORK
/**
 * @brief Handle one operation in an isolated directory created by the fault controller.
 * @param mode Prepare a copy, perform a traced update, or verify it twice.
 * @param limit Group size selected by the fault controller.
 * @param boundary Expected intermediate prefix in a sliced test or zero for whole groups.
 * @param timed Force all writes through the deadline worker.
 * @param rewrite Check repeated same-size replacements spanning multiple slices.
 */
void Fault(std::string_view mode, int limit, int boundary, bool timed, bool rewrite) {
    const Path path = "data", witness = "expected";
    if (mode == "prepare") {
        PRESSURE_CHECK(!std::filesystem::exists(witness));
        const auto    id = Seed(path, limit, rewrite);
        std::ofstream record(witness);
        record << id << '\n';
        record.close();
        PRESSURE_CHECK(record.good());
        return;
    }
    Id            base = 0;
    std::ifstream record(witness);
    PRESSURE_CHECK((record >> base) && base > 0);
    if (mode == "write") {
        if (rewrite) {
            Rewrite(path, true, false);
        } else {
            Spill(path, limit, true, boundary, timed);
        }
    }
    if (rewrite) {
        PRESSURE_CHECK(mode == "verify");
        const auto prefix = RecoverRewrites(path, base);
        PRESSURE_CHECK(prefix == RecoverRewrites(path, base));
        Inspect(path);
        std::puts(
            !prefix                   ? "old"
            : prefix == kRewriteCount ? "new"
            : prefix == kRewriteSlice ? "first"
                                      : "second");
        return;
    }
    PRESSURE_CHECK(mode == "verify");
    const auto prefix = Recover(path, base, limit, boundary);
    if (limit == kCheckpointGroup) {
        /*
         * Neither private descriptor is recoverable. A restart must see
         * the seeded root or the complete tail, even after a torn write.
         */
        PRESSURE_CHECK(!prefix || prefix == 2 * limit + 1);
    }
    PRESSURE_CHECK(prefix == Recover(path, base, limit, boundary));
    Inspect(path);
    std::puts(
        !prefix                   ? "old"
        : prefix == 2 * limit + 1 ? "new"
        : prefix == 2 * limit     ? "second"
                                  : "first");
}
#endif

}

/**
 * @brief Run the normal pressure regression or one isolated process for the fault sweep.
 * @param argc Argument count.
 * @param argv Optional ceiling width, file limit and slice, or fault, controller operation and job.
 * @return Zero after every independent byte comparison passes.
 */
int main(int argc, char** argv) {
#ifdef STRATA_TEST_FORK
    if (argc == 4 && std::string_view(argv[1]) == "fault") {
        const std::string_view job        = argv[3];
        const int              boundary   = job == "sliced-spill"   ? kSmallGroup
                                            : job == "linked-spill" ? kSmallGroup + 2
                                                                    : 0;
        const bool             timed      = job == "timed-spill";
        const bool             checkpoint = job == "checkpoint-spill";
        const bool             rewrite    = job == "rewrite-spill";
        PRESSURE_CHECK(
            job == "spill" || job == "wide-spill" || checkpoint || boundary || timed || rewrite);
        const int limit = checkpoint            ? kCheckpointGroup
                          : job == "wide-spill" ? kWideGroup
                                                : kSmallGroup;
        Fault(argv[2], rewrite ? kRewriteCount / 2 : limit, boundary, timed, rewrite);
        return 0;
    }
#endif
    const bool ceiling = argc >= 3 && argc <= 5 && std::string_view(argv[1]) == "ceiling";
    PRESSURE_CHECK(argc == 1 || ceiling);
    const auto root = std::filesystem::temp_directory_path() /
                      ("strata-pressure-" + std::to_string(std::random_device{}()));
    PRESSURE_CHECK(std::filesystem::create_directory(root));
    if (ceiling) {
        const int width = std::atoi(argv[2]);
        PRESSURE_CHECK(width > 0 && width <= 65536);
        const int limit = argc >= 4 ? std::atoi(argv[3]) : 0;
        const int slice = argc == 5 ? std::atoi(argv[4]) : -1;
        PRESSURE_CHECK(argc == 3 || (limit >= 1 && limit <= 65536));
        PRESSURE_CHECK(argc < 5 || (slice >= 0 && slice <= 65536));
        Ceiling(root / "ceiling", width, limit, slice);
        PRESSURE_CHECK(std::filesystem::remove_all(root) > 0);
        return 0;
    }
    constexpr int limit = kSmallGroup;
    const auto    path  = root / "spill";
    const auto    base  = Seed(path, limit);
    Spill(path, limit, false);
    PRESSURE_CHECK(Recover(path, base, limit) == (2 * limit + 1));
    Inspect(path);
    for (int boundary : {limit, limit + 2}) {
        const auto sliced   = root / ("slice-" + std::to_string(boundary));
        const auto snapshot = Seed(sliced, limit);
        Spill(sliced, limit, false, boundary);
        PRESSURE_CHECK(Recover(sliced, snapshot, limit, boundary) == 2 * limit + 1);
        Inspect(sliced);
    }
    Aliases(root / "aliases");
    Promotion(root / "promote-image", true);
    Promotion(root / "promote-fragments", false);
    if (!TestOptions().log_wal_) {
        if (TestOptions().metadata_backend_ == MetadataBackend::LOG) {
            const auto checkpoint = root / "checkpoint";
            const auto stable     = Seed(checkpoint, kCheckpointGroup);
            Spill(checkpoint, kCheckpointGroup, false);
            PRESSURE_CHECK(
                Recover(checkpoint, stable, kCheckpointGroup) == 2 * kCheckpointGroup + 1);
            Inspect(checkpoint);
        }
#ifndef STRATA_NO_CACHE
        for (const bool closeWriter : {false, true}) {
            const auto rewritten = root / (closeWriter ? "rewrites-close" : "rewrites");
            const auto baseline  = Seed(rewritten, kRewriteCount / 2, true);
            Rewrite(rewritten, false, closeWriter);
            PRESSURE_CHECK(RecoverRewrites(rewritten, baseline) == kRewriteCount);
            Inspect(rewritten);
        }
#endif
        Schedule(root / "bytes", 11, false);
        Schedule(root / "whole", 0, false);
        Schedule(root / "timer", 11, true);
        Overwrite(root / "overwrite");
        if (!std::getenv("STRATA_TEST_WORKSPACES")) {
            Retry(root / "retry");
        }
    }
    PRESSURE_CHECK(std::filesystem::remove_all(root) > 0);
    return 0;
}
