/**
 * @file grouped.cc
 * @brief Verify delayed visibility, shared transactions and resumable segment reclamation.
 */

#include "backend.h"

#include <components/strata/fs/dev.h>

#include "../../components/strata/fs/profile.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <thread>

namespace {

using namespace XOS::Strata;
using Bytes = std::vector<unsigned char>;

/**
 * @brief Preserve the source location when a storage invariant fails.
 * @param ok Result under test.
 * @param line Line of the failing check.
 */
void Check(bool ok, int line) {
    if (!ok) {
        std::fprintf(stderr, "Grouped operations failed at line %d, errno %d\n", line, errno);
        std::abort();
    }
}

#define STRATA_EXPECT(expr) Check((expr), __LINE__)

/**
 * @brief Abort only a failed namespace mutation and keep earlier visible names.
 * @param file Private container path.
 */
void Metadata(const std::filesystem::path& file) {
    Options options                = TestOptions();
    options.max_files_             = 2;
    options.metadata_batch_size_   = 4;
    options.writeback_interval_ms_ = 0;
    options.gc_interval_ms_        = 0;
    Version info;
    {
        Volume volume;
        STRATA_EXPECT(volume.Attach(file, options) == 0);
#ifndef STRATA_NO_PERF
        Detail::Profile profile;
        Detail::current_profile = &profile;
#endif
        for (auto path : {"/one", "/two"}) {
            auto fd = volume.Open(path, O_RDWR | O_CREAT);
            STRATA_EXPECT(fd >= 0 && volume.Close(fd) == 0);
        }
        STRATA_EXPECT(volume.Open("/three", O_CREAT | O_RDWR) < 0 && errno == ENOSPC);
        STRATA_EXPECT(volume.Stat("/three", info) < 0 && errno == ENOENT);
        STRATA_EXPECT(volume.Stat("/two", info) == 0 && volume.Stat("/one", info) == 0);
        STRATA_EXPECT(volume.Rename("/one", "/renamed") == 0);
#ifndef STRATA_NO_PERF
        STRATA_EXPECT(profile.commits_ == 0);
#endif
        STRATA_EXPECT(volume.Unlink("/two") == 0);
#ifndef STRATA_NO_PERF
        STRATA_EXPECT(profile.commits_ == 1 && profile.syncs_ > 0);
        Detail::current_profile = nullptr;
#endif
        STRATA_EXPECT(volume.Mkdir("/dir") == 0 && volume.Flush() == 0);
    }
    options.metadata_batch_size_ = 0;
    Volume volume;
    STRATA_EXPECT(volume.Attach(file, options) == 0);
    STRATA_EXPECT(volume.Stat("/one", info) < 0 && errno == ENOENT);
    STRATA_EXPECT(volume.Stat("/two", info) < 0 && errno == ENOENT);
    STRATA_EXPECT(volume.Stat("/three", info) < 0 && errno == ENOENT);
    STRATA_EXPECT(volume.Stat("/renamed", info) == 0 && volume.Stat("/dir", info) == 0);
#ifndef STRATA_NO_PERF
    Detail::Profile profile;
    Detail::current_profile = &profile;
    STRATA_EXPECT(volume.Rmdir("/dir") == 0 && profile.commits_ == 1);
    Detail::current_profile = nullptr;
#endif
}

/**
 * @brief Resolve queued names when a child, replacement or new owner depends on them.
 * @param file New test volume.
 */
void Names(const std::filesystem::path& file) {
    Options options                = TestOptions();
    options.writeback_interval_ms_ = 0;
    options.gc_interval_ms_        = 0;
    Volume volume;
    STRATA_EXPECT(volume.Attach(file, options) == 0);
    auto create = [&](const char* path) {
        auto fd = volume.Open(path, O_RDWR | O_CREAT | O_EXCL);
        STRATA_EXPECT(fd >= 0 && volume.Close(fd) == 0);
    };
    STRATA_EXPECT(volume.Mkdir("/left") == 0 && volume.Mkdir("/right") == 0);
    create("/left/a");
    STRATA_EXPECT(volume.Open("/left/a/b", O_CREAT | O_RDWR) < 0 && errno == ENOTDIR);
    STRATA_EXPECT(volume.Rename("/left/a", "/left/b") == 0);
    create("/left/a");
    STRATA_EXPECT(volume.Open("/left/b", O_CREAT | O_EXCL | O_RDWR) < 0 && errno == EEXIST);
    create("/right/name");
    STRATA_EXPECT(volume.Rename("/left", "/right") < 0 && errno == ENOTEMPTY);
    STRATA_EXPECT(volume.Unlink("/right/name") == 0);
    STRATA_EXPECT(volume.Rename("/left", "/right") == 0 && volume.Shutdown() == 0);
    Volume  reopened;
    Version info;
    STRATA_EXPECT(reopened.Attach(file, options) == 0 && reopened.VerifyStorage() == 0);
    STRATA_EXPECT(reopened.Stat("/left", info) < 0 && errno == ENOENT);
    STRATA_EXPECT(reopened.Stat("/right/name", info) < 0 && errno == ENOENT);
    STRATA_EXPECT(reopened.Stat("/right/a", info) == 0);
    STRATA_EXPECT(reopened.Stat("/right/b", info) == 0);
}

/**
 * @brief Exercise sparse and dense write overlays across descriptors and a workspace boundary.
 * @param file Fresh volume path.
 * @param cache Whole-image cache budget or zero.
 */
void Overlay(const std::filesystem::path& file, std::int64_t cache) {
    Options options                = TestOptions();
    options.cache_bytes_           = cache;
    options.compression_           = 0;
    options.writeback_interval_ms_ = 0;
    options.gc_interval_ms_        = 0;
    options.block_size_            = 4 * 1024 * 1024;
    std::mt19937 random(139);
    Bytes        original(3 * 1024 * 1024);
    for (auto& byte : original) {
        byte = random();
    }
    Bytes        expected = original;
    Bytes        actual(original.size());
    std::int64_t pending = 0;
    Volume       volume;
    STRATA_EXPECT(volume.Attach(file, options) == 0);
    auto fd     = volume.Open("/file", O_RDWR | O_CREAT);
    auto reader = volume.Open("/file", O_RDONLY);
    STRATA_EXPECT(fd >= 0 && reader >= 0);
    STRATA_EXPECT(
        volume.Write(fd, original.data(), original.size()) ==
        static_cast<std::int64_t>(original.size()));
    STRATA_EXPECT(volume.Flush() == 0);
#ifndef STRATA_NO_HISTORY
    std::int64_t saved = 0;
    STRATA_EXPECT(volume.CreateSnapshot(saved, "before overwrite") == 0);
#endif

    /*
     * Cover four complete pages in reverse order, then shadow each cell twice.
     */
    Bytes patch(4096);
    for (int i = 0; i < 192; ++i) {
        std::fill(patch.begin(), patch.end(), static_cast<unsigned char>(i + 1));
        auto offset = (63 - i % 64) * patch.size();
        STRATA_EXPECT(volume.Pwrite(fd, patch.data(), patch.size(), offset) == 4096);
        std::copy(patch.begin(), patch.end(), expected.begin() + offset);
        if (i == 78 || i == 181) {
            STRATA_EXPECT(volume.Pread(reader, actual.data(), 262144, 0) == 262144);
            STRATA_EXPECT(std::equal(actual.begin(), actual.begin() + 262144, expected.begin()));
        }
    }
    STRATA_EXPECT(volume.Read(reader, actual.data(), 8192) == 8192);
    STRATA_EXPECT(std::equal(actual.begin(), actual.begin() + 8192, expected.begin()));
    STRATA_EXPECT(volume.PendingBytes(pending) == 0 && pending > 0);
#ifndef STRATA_NO_HISTORY
    Version entry;
    STRATA_EXPECT(volume.StatVersion("/file", saved, entry) == 0);
    STRATA_EXPECT(volume.PreadVersion("/file", saved, actual.data(), 8192, 0) == 8192);
    STRATA_EXPECT(std::equal(actual.begin(), actual.begin() + 8192, original.begin()));
    STRATA_EXPECT(volume.PendingBytes(pending) == 0 && pending > 0);
#endif
#ifndef STRATA_NO_PERF
    Detail::Profile profile;
    Detail::current_profile = &profile;
#endif
    STRATA_EXPECT(volume.Flush() == 0);
#ifndef STRATA_NO_PERF
    Detail::current_profile = nullptr;
    if (!cache) {
        STRATA_EXPECT(profile.covered_ == 4 && profile.shadowed_ == 128);
    }
#endif
    STRATA_EXPECT(volume.Pwrite(fd, "abcde", 5, 65534) == 5);
    STRATA_EXPECT(volume.Pwrite(fd, "XY", 2, 65535) == 2);
    STRATA_EXPECT(volume.Pwrite(fd, "end", 3, expected.size()) == 3);
    std::copy_n("aXYde", 5, expected.begin() + 65534);
    expected.insert(expected.end(), {'e', 'n', 'd'});
    actual.resize(expected.size());
    STRATA_EXPECT(
        volume.Pread(reader, actual.data(), actual.size(), 0) ==
        static_cast<std::int64_t>(expected.size()));
    STRATA_EXPECT(actual == expected && volume.PendingBytes(pending) == 0 && pending > 0);
    auto other = volume.Open("/file", O_RDONLY);
    STRATA_EXPECT(
        other >= 0 &&
        volume.Lseek(other, 0, SEEK_END) == static_cast<std::int64_t>(expected.size()));
    STRATA_EXPECT(volume.Pread(other, actual.data(), 3, original.size()) == 3);
    STRATA_EXPECT(std::equal(actual.begin(), actual.begin() + 3, "end"));
    STRATA_EXPECT(volume.Close(other) == 0 && volume.ReadFile("//file", actual) == 0);
    STRATA_EXPECT(actual == expected && volume.PendingBytes(pending) == 0 && pending > 0);

    /*
     * The final kept byte is in the middle of a leaf. Re-extension must never
     * reveal the old suffix, even across multiple leaf buckets.
     */
    constexpr int kKeep = 65537;
    STRATA_EXPECT(volume.Ftruncate(fd, 131072) == 0 && volume.Ftruncate(fd, kKeep) == 0);
    STRATA_EXPECT(volume.Pread(reader, actual.data(), 4096, kKeep - 1) == 1);
    STRATA_EXPECT(
        actual[0] == expected[kKeep - 1] && volume.Pread(reader, actual.data(), 1, kKeep) == 0);
    STRATA_EXPECT(volume.PendingBytes(pending) == 0 && pending > 0);
    STRATA_EXPECT(
        volume.ReadFile("/file", actual) == 0 && actual.size() == kKeep &&
        std::equal(actual.begin(), actual.end(), expected.begin()));
    STRATA_EXPECT(volume.Lseek(reader, 0, SEEK_END) == kKeep);
    STRATA_EXPECT(volume.PendingBytes(pending) == 0 && pending > 0);
    STRATA_EXPECT(volume.Ftruncate(fd, original.size()) == 0);
    expected.resize(kKeep);
    expected.resize(original.size());
    STRATA_EXPECT(volume.ReadFile("/file", actual) == 0 && actual == expected);
    STRATA_EXPECT(volume.Truncate("/file", 4096) == 0 && volume.Flush() == 0);
    STRATA_EXPECT(volume.Pwrite(fd, "obsolete", 8, 0) == 8);
#ifndef STRATA_NO_PERF
    profile                 = {};
    Detail::current_profile = &profile;
#endif
    STRATA_EXPECT(volume.Truncate("/file", 0) == 0);
#ifndef STRATA_NO_PERF
    STRATA_EXPECT(profile.commits_ == 0 && profile.writes_ == 0);
    Detail::current_profile = nullptr;
#endif
    STRATA_EXPECT(volume.Pread(reader, actual.data(), 1, 0) == 0);
    STRATA_EXPECT(volume.Fsync(fd) == 0 && volume.Close(reader) == 0 && volume.Close(fd) == 0);
    STRATA_EXPECT(volume.Reclaim() == 0 && volume.ReadFile("/file", actual) == 0 && actual.empty());
#ifndef STRATA_NO_HISTORY
    actual.resize(original.size());
    STRATA_EXPECT(
        volume.PreadVersion("/file", saved, actual.data(), actual.size(), 0) ==
            static_cast<std::int64_t>(original.size()) &&
        actual == original);
    STRATA_EXPECT(volume.Rollback(saved) == 0);
    STRATA_EXPECT(volume.ReadFile("/file", actual) == 0 && actual == original);
#endif
}

/**
 * @brief Check restart and bounded progress after a partial shrink and path reuse.
 * @param file Fresh container path.
 */
void Reclamation(const std::filesystem::path& file) {
    Options options                = TestOptions();
    options.block_size_            = 16384;
    options.page_size_             = 4096;
    options.compression_           = 0;
    options.cache_bytes_           = 0;
    options.gc_interval_ms_        = 0;
    options.writeback_interval_ms_ = 0;
    options.reclaim_segments_      = 2;
    Bytes bytes(16 * 16384);
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        bytes[i] = static_cast<unsigned char>(1 + i / 4096);
    }
    Space before, after;
    {
        Volume volume;
        STRATA_EXPECT(volume.Attach(file, options) == 0);
        int fd = volume.Open("/drop", O_CREAT | O_RDWR);
        STRATA_EXPECT(fd >= 0 && volume.Write(fd, bytes.data(), bytes.size()) == 262144);
        STRATA_EXPECT(volume.Ftruncate(fd, 32768) == 0 && volume.Flush() == 0);
        STRATA_EXPECT(volume.Ftruncate(fd, 0) == 0 && volume.Close(fd) == 0);
        STRATA_EXPECT(volume.Usage(before) == 0 && before.payload_ == 262144);
        STRATA_EXPECT(volume.Unlink("/drop") == 0);
        fd = volume.Open("/drop", O_CREAT | O_RDWR);
        STRATA_EXPECT(fd >= 0 && volume.Write(fd, "new", 3) == 3 && volume.Close(fd) == 0);
    }
    Volume volume;
    STRATA_EXPECT(volume.Attach(file, options) == 0);
    bool more = false;
    STRATA_EXPECT(
        Dev::TriggerMaintenance(volume) == Dev::Status::SUCCESS &&
        Dev::WaitForMaintenance(volume, &more) == Dev::Status::SUCCESS && more);
    STRATA_EXPECT(volume.Usage(after) == 0 && after.payload_ == 262144 - 32768 + 3);
    for (int i = 0; more && i < 16; ++i) {
        STRATA_EXPECT(volume.TriggerMaintenance() == 0 && volume.WaitForMaintenance(&more) == 0);
    }
    STRATA_EXPECT(!more && volume.Usage(after) == 0 && after.payload_ == 3);
    Bytes result;
    STRATA_EXPECT(volume.ReadFile("/drop", result) == 0 && result == Bytes({'n', 'e', 'w'}));
}

/**
 * @brief Verify timer publication and coherent readers across concurrent maintenance requests.
 * @param file Test-owned volume path.
 */
void Concurrent(const std::filesystem::path& file) {
    Options options                = TestOptions();
    options.writeback_interval_ms_ = 40;
    options.gc_interval_ms_        = 0;
    options.reclaim_pages_         = 0;
    Volume volume;
    STRATA_EXPECT(volume.Attach(file, options) == 0);
    STRATA_EXPECT(volume.Mkdir("/timer") == 0);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
    bool       more     = true;
    while (more) {
        STRATA_EXPECT(volume.WaitForMaintenance(&more) == 0);
        STRATA_EXPECT(std::chrono::steady_clock::now() < deadline);
        if (more) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    }
    int fd     = volume.Open("/timer/file", O_RDWR | O_CREAT);
    int reader = volume.Open("/timer/file", O_RDONLY);
    STRATA_EXPECT(fd >= 0 && reader >= 0 && volume.Flush() == 0);

    /*
     * Release the reader only after the writer has returned. With no subsequent
     * mutation until acknowledgment, the read must always see that exact image.
     */
    std::atomic<int> step{0};
    std::thread      consumer([&] {
        Bytes actual(4096);
        for (int i = 1; i <= 128; ++i) {
            step.wait(2 * i - 2, std::memory_order_acquire);
            STRATA_EXPECT(volume.Pread(reader, actual.data(), actual.size(), 0) == 4096);
            STRATA_EXPECT(
                std::all_of(actual.begin(), actual.end(), [i](auto value) { return value == i; }));
            step.store(2 * i, std::memory_order_release);
            step.notify_one();
        }
    });
    Bytes            input(4096);
    for (int i = 1; i <= 128; ++i) {
        std::fill(input.begin(), input.end(), static_cast<unsigned char>(i));
        STRATA_EXPECT(volume.Pwrite(fd, input.data(), input.size(), 0) == 4096);
        if (i % 16 == 0) {
            STRATA_EXPECT(volume.TriggerMaintenance() == 0);
        }
        step.store(2 * i - 1, std::memory_order_release);
        step.notify_one();
        step.wait(2 * i - 1, std::memory_order_acquire);
    }
    consumer.join();
    STRATA_EXPECT(volume.WaitForMaintenance(&more) == 0 && !more);
    STRATA_EXPECT(volume.Close(reader) == 0 && volume.Close(fd) == 0);
}

/**
 * @brief Verify one transaction for interleaved writes and isolation of the preceding snapshot.
 * @param file Private container path.
 * @param cache Full-image budget or zero for sparse runs.
 */
void Interleaved(const std::filesystem::path& file, std::int64_t cache) {
    Options options                = TestOptions();
    options.writeback_interval_ms_ = 0;
    options.gc_interval_ms_        = 0;
    options.cache_bytes_           = cache;
    options.compression_           = 0;
    options.writeback_files_       = 8;
    std::array<int, 8>   fds{};
    std::array<Bytes, 8> expected;
    Volume               volume;
    STRATA_EXPECT(volume.Attach(file, options) == 0);
    auto name = [](int i) { return "/item" + std::to_string(i); };
    for (int i = 0; i < 8; ++i) {
        fds[i] = volume.Open(name(i), O_CREAT | O_RDWR);
        STRATA_EXPECT(fds[i] >= 0);
    }
    STRATA_EXPECT(volume.Flush() == 0);
    for (int i = 0; i < 8; ++i) {
        expected[i].assign(131072, static_cast<unsigned char>(i + 1));
        STRATA_EXPECT(volume.Write(fds[i], expected[i].data(), expected[i].size()) == 131072);
    }
    STRATA_EXPECT(volume.Flush() == 0);
#ifndef STRATA_NO_HISTORY
    std::int64_t before = 0;
    STRATA_EXPECT(volume.CreateSnapshot(before, "all original") == 0);
#endif
    std::mt19937 random(724);
    Bytes        actual, patch(4096);
    std::int64_t pending = 0;
#ifndef STRATA_NO_PERF
    Detail::Profile profile;
    Detail::current_profile = &profile;
#endif

    /*
     * Repeated, overlapping and cross-page writes must all be observable
     * through independent readers before the group is published.
     */
    for (int step = 0; step < 1024; ++step) {
        const int index = step % 8;
        const int pos   = random() % (131072 - patch.size());
        std::generate(
            patch.begin(), patch.end(), [&] { return static_cast<unsigned char>(random()); });
        STRATA_EXPECT(volume.Pwrite(fds[index], patch.data(), patch.size(), pos) == 4096);
        std::copy(patch.begin(), patch.end(), expected[index].begin() + pos);
    }
    for (int i = 0; i < 8; ++i) {
        auto reader = volume.Open(name(i), O_RDONLY);
        STRATA_EXPECT(
            reader >= 0 && volume.ReadFile(name(i), actual) == 0 && actual == expected[i]);
        STRATA_EXPECT(volume.Pread(reader, actual.data(), actual.size(), 0) == 131072);
        STRATA_EXPECT(actual == expected[i] && volume.Close(reader) == 0);
    }
    STRATA_EXPECT(volume.PendingBytes(pending) == 0 && pending >= 1024 * 4096);
#ifndef STRATA_NO_PERF
    STRATA_EXPECT(!profile.commits_ && !profile.syncs_);
#endif
    STRATA_EXPECT(volume.Flush() == 0);
#ifndef STRATA_NO_PERF
    Detail::current_profile = nullptr;
    STRATA_EXPECT(profile.commits_ == 1 && profile.syncs_ > 0);
#endif
    STRATA_EXPECT(volume.PendingBytes(pending) == 0 && !pending);

    /*
     * A snapshot consumes the entire next group. Verify every file after
     * alternating between the two workspaces and reopening the selected one.
     */
    for (int i = 0; i < 8; ++i) {
        STRATA_EXPECT(volume.Write(fds[i], "x", 1) == 1);
        expected[i].push_back('x');
        STRATA_EXPECT(volume.Lseek(fds[i], 0, SEEK_END) == 131073);
    }
#ifndef STRATA_NO_HISTORY
    std::int64_t after = 0;
    STRATA_EXPECT(volume.CreateSnapshot(after, "all updated") == 0);
    STRATA_EXPECT(volume.Rollback(before) == 0);
    for (int i = 0; i < 8; ++i) {
        STRATA_EXPECT(volume.ReadFile(name(i), actual) == 0 && actual == Bytes(131072, i + 1));
    }
    STRATA_EXPECT(volume.Rollback(after) == 0);
#endif
    STRATA_EXPECT(volume.Shutdown() == 0);
    Volume reader;
    STRATA_EXPECT(reader.Attach(file, options) == 0 && reader.VerifyStorage() == 0);
    for (int i = 0; i < 8; ++i) {
        STRATA_EXPECT(reader.ReadFile(name(i), actual) == 0 && actual == expected[i]);
    }
}

/**
 * @brief Enforce one memory budget across streams and reserve logical quota before a flush.
 * @param file Fresh container path.
 */
void Budget(const std::filesystem::path& file) {
    Options options                = TestOptions();
    options.page_size_             = 4096;
    options.compression_           = 0;
    options.cache_bytes_           = 0;
    options.writeback_interval_ms_ = 0;
    options.gc_interval_ms_        = 0;
    options.writeback_bytes_       = 4 * 4096;
    options.max_volume_size_       = 6 * 4096;
    for (auto limit : {0, 65537}) {
        Volume invalid;
        options.writeback_files_ = limit;
        STRATA_EXPECT(invalid.Attach(file, options) < 0 && errno == EINVAL);
    }
    options.writeback_files_ = 2;
    Volume volume;
    STRATA_EXPECT(volume.Attach(file, options) == 0);
    int left  = volume.Open("/a", O_CREAT | O_RDWR);
    int right = volume.Open("/b", O_CREAT | O_RDWR);
    STRATA_EXPECT(left >= 0 && right >= 0 && volume.Flush() == 0);

    /*
     * Equal pages also exercise content reuse across two owners in one transaction.
     * The fifth page publishes both files together and starts a new group.
     */
    Bytes        page(4096, 'p'), actual;
    std::int64_t pending = 0;
    for (int i = 0; i < 6; ++i) {
        STRATA_EXPECT(volume.Write(i % 2 ? right : left, page.data(), page.size()) == 4096);
        STRATA_EXPECT(volume.PendingBytes(pending) == 0 && pending == (i % 4 + 1) * 4096);
    }
    STRATA_EXPECT(volume.Write(left, "x", 1) < 0 && errno == ENOSPC);
    STRATA_EXPECT(volume.Flush() == 0 && volume.Shutdown() == 0);
    Volume reopened;
    STRATA_EXPECT(reopened.Attach(file, options) == 0 && reopened.VerifyStorage() == 0);
    for (auto name : {"/a", "/b"}) {
        STRATA_EXPECT(reopened.ReadFile(name, actual) == 0 && actual == Bytes(3 * 4096, 'p'));
    }
}

/**
 * @brief Reclaim duplicate cells before spilling and reuse only the current full sync.
 * @param file Disposable private container.
 * @param cache Content image budget. Zero forces sparse edit records.
 */
void Pressure(const std::filesystem::path& file, std::int64_t cache) {
    auto options                   = TestOptions();
    options.cache_bytes_           = cache;
    options.writeback_bytes_       = 8 * 4096 + 512;
    options.block_size_            = 65536;
    options.page_size_             = 16384;
    options.writeback_interval_ms_ = 0;
    options.gc_interval_ms_        = 0;
    options.compression_           = 0;
    Volume volume;
    STRATA_EXPECT(volume.Attach(file, options) == 0);
    const std::array     names{"/first", "/second"};
    std::array<int, 2>   handles{};
    std::array<Bytes, 2> expected;
    Bytes                actual;
    for (int i = 0; i < 2; ++i) {
        handles[i] = volume.Open(names[i], O_CREAT | O_RDWR);
        expected[i].assign(65536, static_cast<unsigned char>(i + 1));
        STRATA_EXPECT(handles[i] >= 0);
        STRATA_EXPECT(volume.Pwrite(handles[i], expected[i].data(), 65536, 0) == 65536);
        STRATA_EXPECT(volume.ReadFile(names[i], actual) == 0 && actual == expected[i]);
    }
    STRATA_EXPECT(volume.Flush() == 0);
#ifndef STRATA_NO_HISTORY
    std::int64_t saved = 0;
    STRATA_EXPECT(volume.CreateSnapshot(saved, "previous") == 0);
#endif
#ifndef STRATA_NO_PERF
    Detail::Profile profile;
    Detail::current_profile = &profile;
#endif
    /*
     * Sixteen writes share eight distinct cells. Neither file has
     * accumulated its own length when the group first runs out of space.
     */
    for (int step = 0; step < 16; ++step) {
        const int   i    = step % 2;
        const int   cell = (step < 8 ? step % 4 : step - 8) / 2;
        const Bytes patch(4096, static_cast<unsigned char>(step + 7));
        STRATA_EXPECT(volume.Pwrite(handles[i], patch.data(), patch.size(), cell * 4096) == 4096);
        std::copy(patch.begin(), patch.end(), expected[i].begin() + cell * 4096);
    }
    std::int64_t pending = 0;
    STRATA_EXPECT(
        volume.PendingBytes(pending) == 0 && pending >= 8 * 4096 &&
        pending <= options.writeback_bytes_);
#ifndef STRATA_NO_PERF
    STRATA_EXPECT(profile.commits_ == 0 && profile.syncs_ == 0);
#endif
    STRATA_EXPECT(volume.Fsync(handles[0]) == 0);
#ifndef STRATA_NO_PERF
    const auto barriers = options.metadata_backend_ == MetadataBackend::LOG ? 2U : 1U;
    STRATA_EXPECT(profile.commits_ == 1 && profile.syncs_ == barriers);
#endif
    STRATA_EXPECT(volume.Fsync(handles[1]) == 0);
#ifndef STRATA_NO_PERF
    Detail::current_profile = nullptr;
    STRATA_EXPECT(profile.syncs_ == barriers + 1);
#endif
    STRATA_EXPECT(volume.Shutdown() == 0);
    Volume reopened;
    STRATA_EXPECT(reopened.Attach(file, options) == 0 && reopened.VerifyStorage() == 0);
    for (int i = 0; i < 2; ++i) {
        STRATA_EXPECT(reopened.ReadFile(names[i], actual) == 0 && actual == expected[i]);
#ifndef STRATA_NO_HISTORY
        STRATA_EXPECT(
            reopened.PreadVersion(names[i], saved, actual.data(), actual.size(), 0) == 65536);
        STRATA_EXPECT(actual == Bytes(65536, i + 1));
#endif
    }
}

/**
 * @brief Check shared writes, hint collisions, exact close ownership and descriptor recycling.
 * @param file Previously unused host file.
 * @param cache Full-image budget or zero for a sparse write run.
 */
void Aliases(const std::filesystem::path& file, std::int64_t cache) {
    auto options                   = TestOptions();
    options.writeback_interval_ms_ = 0;
    options.gc_interval_ms_        = 0;
    options.cache_bytes_           = cache;
    options.writeback_bytes_       = 65536;
    options.writeback_files_       = 1;
    Volume volume;
    STRATA_EXPECT(volume.Attach(file, options) == 0);
    std::array<int, 67> writers{};
    for (auto& fd : writers) {
        fd = volume.Open("/shared", O_RDWR | O_CREAT);
        STRATA_EXPECT(fd >= 3);
    }

    Bytes expected(65536, 'a'), actual;
    STRATA_EXPECT(volume.Write(writers[0], expected.data(), expected.size()) == 65536);
    STRATA_EXPECT(volume.Flush() == 0);
#ifndef STRATA_NO_HISTORY
    std::int64_t old = 0;
    STRATA_EXPECT(volume.CreateSnapshot(old, "original") == 0);
#endif
    const int reader = volume.Open("/shared", O_RDONLY);
    const int idle   = volume.Open("/shared", O_RDWR);
    STRATA_EXPECT(reader >= 3 && idle >= 3);
#ifndef STRATA_NO_PERF
    Detail::Profile profile;
    Detail::current_profile = &profile;
#endif
    /*
     * The working set is 32 KiB, while the aggregate writes cross the
     * 64 KiB writeback limit repeatedly. Each descriptor has its own cursor.
     */
    std::array<unsigned char, 4096> patch{}, output{};
    for (unsigned i = 0; i < 271; ++i) {
        const auto offset = i % 8 * patch.size();
        patch.fill(static_cast<unsigned char>(i));
        const int fd = writers[i % writers.size()];
        STRATA_EXPECT(volume.Pwrite(fd, patch.data(), patch.size(), offset) == 4096);
        STRATA_EXPECT(volume.Pread(reader, output.data(), output.size(), offset) == 4096);
        STRATA_EXPECT(output == patch);
        std::copy(patch.begin(), patch.end(), expected.begin() + offset);
    }
    std::int64_t pending = 0;
    STRATA_EXPECT(volume.Pwrite(-1, "x", 1, 0) < 0 && errno == EBADF);
    STRATA_EXPECT(volume.Pwrite(reader, "x", 1, 0) < 0 && errno == EBADF);
    STRATA_EXPECT(volume.Close(reader) == 0 && volume.Close(idle) == 0);
    STRATA_EXPECT(
        volume.PendingBytes(pending) == 0 && pending >= 32768 &&
        pending <= options.writeback_bytes_);
#ifndef STRATA_NO_PERF
    STRATA_EXPECT(profile.commits_ == 0 && profile.syncs_ == 0);
    Detail::current_profile = nullptr;
#endif

    /*
     * Closing any contributing writer seals the run. A recycled descriptor
     * must pass the original permission checks on the next generation.
     */
    STRATA_EXPECT(volume.Close(writers[3]) == 0 && volume.PendingBytes(pending) == 0 && !pending);
    const int recycled = volume.Open("/shared", O_RDONLY);
    STRATA_EXPECT(recycled == writers[3]);
    STRATA_EXPECT(volume.Pwrite(writers[0], "z", 1, 31) == 1);
    expected[31] = 'z';
    STRATA_EXPECT(volume.Pwrite(recycled, "q", 1, 31) < 0 && errno == EBADF);
    STRATA_EXPECT(volume.Close(recycled) == 0 && volume.Close(writers[1]) == 0);
    STRATA_EXPECT(volume.PendingBytes(pending) == 0 && pending > 0);
    STRATA_EXPECT(volume.Fsync(writers[0]) == 0 && volume.Shutdown() == 0);

    Volume reopened;
    STRATA_EXPECT(reopened.Attach(file, options) == 0 && reopened.VerifyStorage() == 0);
    STRATA_EXPECT(reopened.ReadFile("/shared", actual) == 0 && actual == expected);
#ifndef STRATA_NO_HISTORY
    STRATA_EXPECT(
        reopened.ReadFileVersion("/shared", old, actual, 65536) == 0 &&
        actual == Bytes(65536, 'a'));
    STRATA_EXPECT(
        reopened.Rollback(old) == 0 && reopened.ReadFile("/shared", actual) == 0 &&
        actual == Bytes(65536, 'a'));
#endif
    STRATA_EXPECT(reopened.Shutdown() == 0);
}

/**
 * @brief Cover cache overflow, append aliases and a failed multi-file commit with retry.
 * @param file Disposable volume with a small write budget.
 */
void StreamRetry(const std::filesystem::path& file) {
    Options options                = TestOptions();
    options.compression_           = 0;
    options.writeback_interval_ms_ = 0;
    options.gc_interval_ms_        = 0;
    options.cache_bytes_           = 65536;
    options.writeback_bytes_       = 512 * 1024;
    options.writeback_files_       = 2;
    Volume volume;
    STRATA_EXPECT(volume.Attach(file, options) == 0);
    auto left  = volume.Open("/left", O_RDWR | O_CREAT);
    auto right = volume.Open("/right", O_RDWR | O_CREAT | O_APPEND);
    auto alias = volume.Open("/right", O_RDWR | O_APPEND);
    auto third = volume.Open("/other", O_RDWR | O_CREAT);
    STRATA_EXPECT(left >= 0 && right >= 0 && alias >= 0 && third >= 0 && volume.Flush() == 0);

    /*
     * The first append starts at the end of a full cached image. Force the
     * retry path to retain a linear suffix and an unrelated dense image.
     */
    Bytes a(65536, 'a'), b(4 * 65536, 'b'), actual;
    STRATA_EXPECT(volume.Write(left, a.data(), a.size()) == 65536 && volume.Flush() == 0);
    STRATA_EXPECT(volume.SetCapacity(std::filesystem::file_size(file)) == 0);
    STRATA_EXPECT(volume.Write(left, b.data(), b.size()) == 4 * 65536);
    a.insert(a.end(), b.begin(), b.end());
    STRATA_EXPECT(volume.Write(right, "abc", 3) == 3);
    STRATA_EXPECT(volume.Flush() < 0 && errno == ENOSPC);
    STRATA_EXPECT(volume.ReadFile("/left", actual) == 0 && actual == a);
    STRATA_EXPECT(volume.Pread(left, actual.data(), 16, 65528) == 16);
    STRATA_EXPECT(std::equal(actual.begin(), actual.begin() + 16, a.begin() + 65528));
    STRATA_EXPECT(volume.ReadFile("/right", actual) == 0 && actual == Bytes({'a', 'b', 'c'}));
    STRATA_EXPECT(volume.SetCapacity(0) == 0);
    STRATA_EXPECT(volume.Pwrite(left, "x", 1, 65537) == 1);
    a[65537] = 'x';
    STRATA_EXPECT(volume.Flush() == 0);
    STRATA_EXPECT(volume.ReadFile("/left", actual) == 0 && actual == a);

    /*
     * Closing a writer only drains its own file. Changing append descriptors
     * must observe the pending EOF. A third active file forces a group spill.
     */
    STRATA_EXPECT(volume.Pwrite(left, "z", 1, 0) == 1);
    STRATA_EXPECT(volume.Write(right, "d", 1) == 1);
    STRATA_EXPECT(volume.Close(left) == 0);
    std::int64_t pending = 0;
    STRATA_EXPECT(volume.PendingBytes(pending) == 0 && pending > 0);
    STRATA_EXPECT(volume.Write(alias, "e", 1) == 1);
    STRATA_EXPECT(
        volume.ReadFile("/right", actual) == 0 && actual == Bytes({'a', 'b', 'c', 'd', 'e'}));
    STRATA_EXPECT(volume.Write(third, "f", 1) == 1);
    left = volume.Open("/left", O_RDWR);
    STRATA_EXPECT(left >= 0 && volume.Pwrite(left, "y", 1, 1) == 1);
    STRATA_EXPECT(volume.Fsync(left) == 0 && volume.Shutdown() == 0);
    Volume reopened;
    STRATA_EXPECT(reopened.Attach(file, options) == 0 && reopened.VerifyStorage() == 0);
    a[0] = 'z';
    a[1] = 'y';
    STRATA_EXPECT(reopened.ReadFile("/left", actual) == 0 && actual == a);
    STRATA_EXPECT(reopened.ReadFile("/other", actual) == 0 && actual == Bytes({'f'}));
    STRATA_EXPECT(
        reopened.ReadFile("/right", actual) == 0 && actual == Bytes({'a', 'b', 'c', 'd', 'e'}));
}

#ifndef STRATA_NO_CACHE
/**
 * @brief Read across the private stream boundary, abort publication and retry all bytes.
 * @param file Fresh container path.
 */
void Window(const std::filesystem::path& file) {
    Options options                = TestOptions();
    options.compression_           = 0;
    options.writeback_interval_ms_ = 0;
    options.gc_interval_ms_        = 0;
    options.page_size_             = 4096;
    options.block_size_            = 16384;
    options.cache_bytes_           = 65536;
    options.writeback_bytes_       = 65536;
    Bytes        expected(131072), actual;
    std::mt19937 random(235);
    std::generate(expected.begin(), expected.end(), [&] { return random(); });
    Volume volume;
    STRATA_EXPECT(volume.Attach(file, options) == 0);
    int writer = volume.Open("/seq", O_CREAT | O_RDWR);
    int reader = volume.Open("/seq", O_RDONLY);
    STRATA_EXPECT(writer >= 0 && reader >= 0 && volume.Flush() == 0);
#ifndef STRATA_NO_PERF
    Detail::Profile profile;
    Detail::current_profile = &profile;
#endif
    for (std::size_t i = 0; i < expected.size(); i += 4096) {
        STRATA_EXPECT(volume.Write(writer, expected.data() + i, 4096) == 4096);
    }
    std::int64_t pending = 0;
    STRATA_EXPECT(volume.PendingBytes(pending) == 0 && pending == 65536);
    actual.resize(5);
    STRATA_EXPECT(volume.Pread(reader, actual.data(), 5, 65534) == 5);
    STRATA_EXPECT(std::equal(actual.begin(), actual.end(), expected.begin() + 65534));
    STRATA_EXPECT(volume.ReadFile("/seq", actual) == 0 && actual == expected);
#ifndef STRATA_NO_PERF
    STRATA_EXPECT(profile.writes_ > 0 && profile.commits_ == 0);
    Detail::current_profile = nullptr;
#endif
    STRATA_EXPECT(volume.SetCapacity(std::filesystem::file_size(file)) == 0);
    STRATA_EXPECT(volume.Flush() < 0 && errno == ENOSPC);
    STRATA_EXPECT(volume.ReadFile("/seq", actual) == 0 && actual == expected);
    STRATA_EXPECT(volume.SetCapacity(0) == 0 && volume.Flush() == 0);
    STRATA_EXPECT(volume.Pread(reader, actual.data(), 131072, 0) == 131072 && actual == expected);
    STRATA_EXPECT(volume.Pwrite(writer, "abcde", 5, 65534) == 5);
    std::copy_n("abcde", 5, expected.begin() + 65534);
    STRATA_EXPECT(volume.ReadFile("/seq", actual) == 0 && actual == expected);
    STRATA_EXPECT(volume.Fsync(writer) == 0 && volume.Shutdown() == 0);

    Volume reopened;
    STRATA_EXPECT(reopened.Attach(file, options) == 0 && reopened.VerifyStorage() == 0);
    STRATA_EXPECT(reopened.ReadFile("/seq", actual) == 0 && actual == expected);
}

#endif

/**
 * @brief Alternate independent readers and writers through reuse, eviction and rollback.
 * @param file Fresh container path.
 */
void Alternating(const std::filesystem::path& file) {
    Options options                = TestOptions();
    options.compression_           = 0;
    options.writeback_interval_ms_ = 0;
    options.gc_interval_ms_        = 0;
    options.page_size_             = 4096;
    options.block_size_            = 16384;
    options.cache_bytes_           = 65536;
    std::array<int, 8>   readers{}, writers{};
    std::array<Bytes, 8> expected;
    Bytes                actual(4096);
    const auto           path = [](int n) { return "/number-" + std::to_string(n); };
    {
        Volume volume;
        STRATA_EXPECT(volume.Attach(file, options) == 0);
#ifndef STRATA_NO_PERF
        Detail::Profile profile;
        Detail::current_profile = &profile;
#endif
        for (int i = 0; i < 8; ++i) {
            auto fd = volume.Open(path(i), O_CREAT | O_RDWR);
            expected[i].assign(8192, static_cast<unsigned char>(i + 1));
            STRATA_EXPECT(fd >= 0 && volume.Write(fd, expected[i].data(), 8192) == 8192);
        }
#ifndef STRATA_NO_PERF
        STRATA_EXPECT(profile.commits_ == 0 && profile.syncs_ == 0);
        Detail::current_profile = nullptr;
#endif
        STRATA_EXPECT(volume.Flush() == 0 && volume.Shutdown() == 0);
    }
    Volume volume;
    STRATA_EXPECT(volume.Attach(file, options) == 0);
#ifndef STRATA_NO_HISTORY
    std::int64_t saved = 0;
    STRATA_EXPECT(volume.CreateSnapshot(saved, "eight originals") == 0);
#endif
    for (int i = 0; i < 8; ++i) {
        writers[i] = volume.Open(path(i), O_RDWR);
        readers[i] = volume.Open(path(i), O_RDONLY);
        STRATA_EXPECT(writers[i] >= 0 && readers[i] >= 0);
    }
    for (int round = 0; round < 3; ++round) {
#if !defined(STRATA_NO_CACHE) && !defined(STRATA_NO_PERF)
        Detail::Profile profile;
        Detail::current_profile = &profile;
#endif
        for (int i = 0; i < 8; ++i) {
            const int peer   = (i + 7) % 8;
            const int offset = round == 2 ? 7 : 4100 + round;
            STRATA_EXPECT(volume.Pwrite(writers[i], "Q", 1, offset) == 1);
            expected[i][offset] = 'Q';
            STRATA_EXPECT(volume.Pread(readers[peer], actual.data(), 4096, 0) == 4096);
            STRATA_EXPECT(std::equal(actual.begin(), actual.end(), expected[peer].begin()));
        }
#if !defined(STRATA_NO_CACHE) && !defined(STRATA_NO_PERF)
        STRATA_EXPECT(!profile.commits_ && (round ? !profile.reads_ : profile.reads_ > 0));
        Detail::current_profile = nullptr;
#endif
    }
    STRATA_EXPECT(volume.Flush() == 0);
    for (int i = 0; i < 8; ++i) {
        actual.resize(4096);
#if !defined(STRATA_NO_CACHE) && !defined(STRATA_NO_PERF)
        Detail::Profile profile;
        Detail::current_profile = &profile;
#endif
        STRATA_EXPECT(volume.Pread(readers[i], actual.data(), 4096, 0) == 4096);
        STRATA_EXPECT(std::equal(actual.begin(), actual.end(), expected[i].begin()));
#if !defined(STRATA_NO_CACHE) && !defined(STRATA_NO_PERF)
        Detail::current_profile = nullptr;
        STRATA_EXPECT(!profile.reads_);
#endif
    }
    for (int i = 0; i < 8; ++i) {
        STRATA_EXPECT(volume.Close(readers[i]) == 0 && volume.Close(writers[i]) == 0);
        STRATA_EXPECT(volume.ReadFile(path(i), actual) == 0 && actual == expected[i]);
    }
#ifndef STRATA_NO_HISTORY
    STRATA_EXPECT(volume.Rollback(saved) == 0);
    for (int i = 0; i < 8; ++i) {
        STRATA_EXPECT(volume.ReadFile(path(i), actual) == 0 && actual == Bytes(8192, i + 1));
    }
#endif
    STRATA_EXPECT(volume.VerifyStorage() == 0);
}

/**
 * @brief Switch between cell lookups and ordered replay under partial overlaps and retries.
 * @param file Empty test volume.
 */
void Cells(const std::filesystem::path& file) {
    Options options                = TestOptions();
    options.compression_           = 0;
    options.writeback_interval_ms_ = 0;
    options.gc_interval_ms_        = 0;
    options.cache_bytes_           = 65536;
    options.writeback_files_       = 8;
    options.writeback_bytes_       = 3 << 20;
    std::array<int, 8>   writers{}, readers{};
    std::array<Bytes, 8> expected;
    Bytes                actual(131072), input(4096);
    std::mt19937         random(9701);
    Volume               volume;
    STRATA_EXPECT(volume.Attach(file, options) == 0);
    for (int i = 0; i < 8; ++i) {
        const auto path = "/cell-" + std::to_string(i);
        writers[i]      = volume.Open(path, O_CREAT | O_RDWR);
        readers[i]      = volume.Open(path, O_RDONLY);
        STRATA_EXPECT(writers[i] >= 0 && readers[i] >= 0);
        expected[i].assign(actual.size(), static_cast<unsigned char>(i + 1));
        STRATA_EXPECT(volume.Write(writers[i], expected[i].data(), actual.size()) == 131072);
    }
    STRATA_EXPECT(volume.Flush() == 0);
    for (int round = 0; round < 3; ++round) {
#ifndef STRATA_NO_PERF
        Detail::Profile profile;
        Detail::current_profile = &profile;
#endif
        for (int i = 0; i < 1024; ++i) {
            /*
             * More than 64 edits per file forces the fallback to sort.
             * The final round also invalidates an already populated index.
             */
            const auto fileIndex = i % 8;
            const auto peer      = (i + 7) % 8;
            const auto pos       = (random() % 32) * 4096;
            std::generate(input.begin(), input.end(), [&] { return random(); });
            STRATA_EXPECT(volume.Pwrite(writers[fileIndex], input.data(), 4096, pos) == 4096);
            std::copy(input.begin(), input.end(), expected[fileIndex].begin() + pos);
            if (round == 2 && i >= 512 && i < 520) {
                STRATA_EXPECT(volume.Pwrite(writers[fileIndex], "cross", 5, 65534) == 5);
                std::copy_n("cross", 5, expected[fileIndex].begin() + 65534);
            }
            const auto offset = !round || i % 7 ? (random() % 32) * 4096 : 65534;
            STRATA_EXPECT(volume.Pread(readers[peer], actual.data(), 4096, offset) == 4096);
            STRATA_EXPECT(
                std::equal(actual.begin(), actual.begin() + 4096, expected[peer].begin() + offset));
        }
#ifndef STRATA_NO_PERF
        /*
         * Four MiB of repeated cell writes fit three MiB after compaction.
         * A sorted or mixed run must drain normally with the same budget.
         */
        Detail::current_profile = nullptr;
        STRATA_EXPECT(round ? profile.commits_ > 0 : !profile.commits_);
#endif
        if (!round) {
            /*
             * Exercise index reuse after a failed commit has reordered records.
             */
            STRATA_EXPECT(volume.SetCapacity(std::filesystem::file_size(file)) == 0);
            STRATA_EXPECT(volume.Flush() < 0 && errno == ENOSPC);
            STRATA_EXPECT(volume.SetCapacity(0) == 0);
            STRATA_EXPECT(volume.Pwrite(writers[0], input.data(), 4096, 0) == 4096);
            std::copy(input.begin(), input.end(), expected[0].begin());
        }
        for (int i = 0; i < 8; ++i) {
            STRATA_EXPECT(volume.Pread(readers[i], actual.data(), 4096, 28672) == 4096);
            STRATA_EXPECT(
                std::equal(actual.begin(), actual.begin() + 4096, expected[i].begin() + 28672));
        }
        STRATA_EXPECT(volume.Flush() == 0);
        for (int i = 0; i < 8; ++i) {
            STRATA_EXPECT(volume.Pread(readers[i], actual.data(), actual.size(), 0) == 131072);
            STRATA_EXPECT(actual == expected[i]);
        }
    }
    STRATA_EXPECT(volume.Shutdown() == 0);
    Volume reopened;
    STRATA_EXPECT(reopened.Attach(file, options) == 0 && reopened.VerifyStorage() == 0);
    for (int i = 0; i < 8; ++i) {
        STRATA_EXPECT(reopened.ReadFile("/cell-" + std::to_string(i), actual) == 0);
        STRATA_EXPECT(actual == expected[i]);
    }
}

#if !defined(STRATA_NO_CACHE) && !defined(STRATA_NO_HISTORY)
/**
 * @brief Exercise incremental hash splits, alias invalidation and descriptor table replacement.
 * @param file New volume with less cache than the open working set.
 */
void DescriptorAliases(const std::filesystem::path& file) {
    auto options                   = TestOptions();
    options.gc_interval_ms_        = 0;
    options.writeback_interval_ms_ = 0;
    options.cache_bytes_           = 65536;
    options.writeback_bytes_       = 1 << 20;
    options.writeback_files_       = 64;
    options.writeback_slice_files_ = 13;
    options.compression_           = 0;

    constexpr unsigned count    = 1103;
    auto               name     = [](unsigned i) { return "/items/" + std::to_string(i); };
    auto               original = [](unsigned i) {
        Bytes data(4096, static_cast<unsigned char>(1 + i % 251));
        data[1] = static_cast<unsigned char>(i / 251);
        return data;
    };
    std::int64_t saved = 0;
    {
        Volume seed;
        STRATA_EXPECT(seed.Attach(file, options) == 0);
        STRATA_EXPECT(seed.Batch([&](Volume& active) {
            STRATA_EXPECT(active.Mkdir("/items") == 0);
            for (unsigned i = 0; i < count; ++i) {
                const int  fd   = active.Open(name(i), O_CREAT | O_EXCL | O_RDWR);
                const auto data = original(i);
                STRATA_EXPECT(fd >= 0 && active.Write(fd, data.data(), data.size()) == 4096);
                STRATA_EXPECT(active.Close(fd) == 0);
            }
            return 0;
        }) == 0);
        STRATA_EXPECT(seed.CreateSnapshot(saved, "before aliases") == 0 && seed.Shutdown() == 0);
    }

    Volume volume;
    STRATA_EXPECT(volume.Attach(file, options) == 0);
    std::vector<Bytes> expected;
    std::vector<int>   writer(count), reader(count);
    Bytes              actual(4096);
    auto               check = [&](int fd, unsigned i) {
        STRATA_EXPECT(volume.Pread(fd, actual.data(), actual.size(), 0) == 4096);
        STRATA_EXPECT(actual == expected[i]);
    };
    for (unsigned i = 0; i < count; ++i) {
        expected.push_back(original(i));
        writer[i] = volume.Open(name(i), O_RDWR);
        check(writer[i], i);
    }
    for (unsigned i = 0; i < count; ++i) {
        reader[i] = volume.Open(name(i), O_RDONLY);
        check(reader[i], i);
    }
    /*
     * Free several whole pages in the middle, then reassign the holes to
     * different names while the high-numbered descriptors remain live.
     */
    for (unsigned i = 100; i < 356; ++i) {
        STRATA_EXPECT(volume.Close(reader[i]) == 0);
    }
    for (const int invalid : {-1, 0, 2, reader[100], reader[211], reader[355], INT32_MAX}) {
        STRATA_EXPECT(volume.Pread(invalid, actual.data(), 1, 0) < 0 && errno == EBADF);
    }
    check(reader.back(), count - 1);
    for (unsigned n = 0; n < 256; ++n) {
        const auto i = 100 + (n * 131 % 256);
        reader[i]    = volume.Open(name(i), O_RDONLY);
        check(reader[i], i);
    }
    STRATA_EXPECT(volume.Pwrite(reader[0], "x", 1, 0) < 0 && errno == EBADF);
    STRATA_EXPECT(volume.Read(reader[1], actual.data(), 2) == 2);
    STRATA_EXPECT(volume.Read(writer[1], actual.data(), 2) == 2 && actual[1] == 0);

    for (unsigned round = 0; round < 4; ++round) {
        for (unsigned n = 0; n < count; ++n) {
            const auto i = (n * 397 + round) % count;
            if (n % 3 == 0) {
                STRATA_EXPECT(volume.Close(reader[i]) == 0);
                reader[i] = volume.Open(name(i), O_RDONLY);
            }
            if (round == 3) {
                expected[i] = original(i);
            } else {
                expected[i][29 + round] ^= 127;
                if (!round && i % 17 == 0) {
                    expected[i].back() = 0;
                }
            }
            if (round == 2 && i % 2) {
                STRATA_EXPECT(volume.Pwrite(writer[i], &expected[i][31], 1, 31) == 1);
            } else {
                STRATA_EXPECT(volume.Pwrite(writer[i], expected[i].data(), 4096, 0) == 4096);
            }
            check(reader[i], i);
            if (n % 47 == 0) {
                STRATA_EXPECT(volume.Close(writer[i]) == 0);
                writer[i] = volume.Open(name(i), O_RDWR);
            }
        }
        STRATA_EXPECT(volume.Flush() == 0);
        bool         changed  = false;
        std::int64_t baseline = 0, differences = 0;
        STRATA_EXPECT(volume.GetVersionState(changed, baseline, differences) == 0);
        STRATA_EXPECT(baseline == saved && changed == (round != 3));
        STRATA_EXPECT(differences == (changed ? count : 0));
        for (unsigned i = 0; i < count; ++i) {
            check(reader[i], i);
            check(writer[i], i);
        }
    }
    std::int64_t duplicate = 0;
    STRATA_EXPECT(volume.CreateSnapshot(duplicate) < 0 && errno == EALREADY);

    /*
     * Abort a group containing a new independent extent and a much larger
     * second writer. Readers must see pending bytes throughout the retry.
     */
    std::mt19937 random(104729);
    Bytes        large(768 * 1024);
    std::generate(large.begin(), large.end(), [&] { return static_cast<unsigned char>(random()); });
    Bytes observed(large.size());
    STRATA_EXPECT(volume.SetCapacity(std::filesystem::file_size(file)) == 0);
    expected[4][31] ^= 91;
    STRATA_EXPECT(volume.Pwrite(writer[4], expected[4].data(), 4096, 0) == 4096);
    STRATA_EXPECT(
        volume.Pwrite(writer[5], large.data(), large.size(), 0) ==
        static_cast<std::int64_t>(large.size()));
    STRATA_EXPECT(volume.Flush() < 0 && errno == ENOSPC);
    for (unsigned pass = 0; pass < 2; ++pass) {
        if (pass) {
            STRATA_EXPECT(volume.SetCapacity(0) == 0 && volume.Flush() == 0);
        }
        check(reader[4], 4);
        check(reader[6], 6);
        STRATA_EXPECT(
            volume.Pread(reader[5], observed.data(), observed.size(), 0) ==
            static_cast<std::int64_t>(large.size()));
        STRATA_EXPECT(observed == large);
    }
    expected[4] = original(4);
    STRATA_EXPECT(volume.Ftruncate(writer[5], 4096) == 0);
    for (const auto i : {4, 5}) {
        STRATA_EXPECT(volume.Pwrite(writer[i], expected[i].data(), 4096, 0) == 4096);
    }
    STRATA_EXPECT(volume.Flush() == 0);
    STRATA_EXPECT(volume.CreateSnapshot(duplicate) < 0 && errno == EALREADY);

    STRATA_EXPECT(volume.Batch([&](Volume& active) {
        STRATA_EXPECT(active.Rename(name(0), name(1)) == 0);
        STRATA_EXPECT(active.Close(reader[2]) == 0);
        STRATA_EXPECT(active.Open(name(3), O_RDWR) >= 0);
        STRATA_EXPECT(active.Pwrite(writer[3], "z", 1, 0) == 1);
        errno = ECANCELED;
        return -1;
    }) < 0);
    for (unsigned i = 0; i < count; ++i) {
        check(reader[i], i);
    }
    STRATA_EXPECT(volume.Rename(name(0), name(1)) == 0);
    STRATA_EXPECT(volume.Unlink(name(2)) == 0);
    const auto moved = volume.Open(name(1), O_RDONLY);
    const auto fresh = volume.Open(name(2), O_CREAT | O_EXCL | O_RDWR);
    STRATA_EXPECT(moved >= 0 && fresh >= 0 && volume.Write(fresh, "new", 3) == 3);
    STRATA_EXPECT(volume.Flush() == 0 && volume.Compact() == 0);
    check(moved, 0);
    STRATA_EXPECT(volume.Pread(fresh, actual.data(), 4096, 0) == 3);
    STRATA_EXPECT(volume.Close(moved) == 0 && volume.Close(fresh) == 0);
    for (unsigned i = 0; i < count; ++i) {
        check(reader[i], i);
        check(writer[i], i);
        STRATA_EXPECT(volume.Close(writer[i]) == 0);
    }
    STRATA_EXPECT(volume.Rollback(saved) == 0);
    for (unsigned i = 0; i < count; ++i) {
        check(reader[i], i);
        STRATA_EXPECT(volume.Close(reader[i]) == 0);
    }
    STRATA_EXPECT(volume.Shutdown() == 0);

    Volume reopened;
    STRATA_EXPECT(reopened.Attach(file, options) == 0 && reopened.VerifyStorage() == 0);
    for (unsigned i = 0; i < count; ++i) {
        STRATA_EXPECT(reopened.ReadFile(name(i), actual) == 0 && actual == original(i));
        STRATA_EXPECT(
            reopened.ReadFileVersion(name(i), saved, actual) == 0 && actual == original(i));
    }
}
#endif

/**
 * @brief Keep failed writes retryable, then reject new work after checked shutdown.
 * @param file Scratch path reused after the first volume releases its lock.
 */
void Shutdown(const std::filesystem::path& file) {
    using Dev::Status;
    Options options                = TestOptions();
    options.writeback_interval_ms_ = 0;
    options.gc_interval_ms_        = 0;
    options.compression_           = 0;
    Volume volume;
    STRATA_EXPECT(!Dev::CanExit(volume) && Dev::RequestShutdown(volume) == Status::NOT_OPEN);
    STRATA_EXPECT(volume.Attach(file, options) == 0);
    STRATA_EXPECT(volume.Batch([&](Volume& active) {
        STRATA_EXPECT(Dev::RequestShutdown(active) == Status::BUSY);
        return 0;
    }) == 0);
    int fd = volume.Open("/stay", O_CREAT | O_RDWR);
    STRATA_EXPECT(fd >= 0 && Dev::Flush(volume) == Status::SUCCESS);
    STRATA_EXPECT(volume.SetCapacity(std::filesystem::file_size(file)) == 0);
    STRATA_EXPECT(volume.Write(fd, "abc", 3) == 3);
    STRATA_EXPECT(Dev::RequestShutdown(volume) == Status::SUCCESS);
    STRATA_EXPECT(Dev::WaitForShutdown(volume) == Status::NO_SPACE);
    STRATA_EXPECT(!volume.CanExit() && volume.GetExitState() == ExitState::FAILED);
    Bytes actual;
    STRATA_EXPECT(volume.ReadFile("/stay", actual) == 0 && actual == Bytes({'a', 'b', 'c'}));
    STRATA_EXPECT(volume.SetCapacity(0) == 0 && volume.Flush() == 0);
    STRATA_EXPECT(volume.Mkdir("/pending") == 0);
    STRATA_EXPECT(volume.Pwrite(fd, "X", 1, 1) == 1);
    STRATA_EXPECT(volume.TriggerMaintenance() == 0);
    STRATA_EXPECT(Dev::RequestShutdown(volume) == Status::SUCCESS);
    STRATA_EXPECT(volume.Write(fd, "lost", 4) < 0 && (errno == EBUSY || errno == EBADF));
    STRATA_EXPECT(volume.TriggerMaintenance() < 0);
    std::thread waiter([&] { STRATA_EXPECT(Dev::Shutdown(volume) == Status::SUCCESS); });
    STRATA_EXPECT(Dev::WaitForShutdown(volume) == Status::SUCCESS);
    waiter.join();
    STRATA_EXPECT(Dev::CanExit(volume) && volume.GetExitState() == ExitState::CLOSED);
    STRATA_EXPECT(
        volume.Shutdown() == 0 && volume.Attach(file, TestOptions()) < 0 && errno == EBADF);
    Version info;
    STRATA_EXPECT(volume.Stat("/stay", info) < 0 && errno == EBADF);

    /*
     * Reopen while the original object still exists. No destructor can have
     * supplied a missing flush or released a stale host lock.
     */
    Volume reopened;
    STRATA_EXPECT(
        reopened.Attach(file, TestOptions()) == 0 && reopened.Stat("/pending", info) == 0);
    STRATA_EXPECT(reopened.ReadFile("/stay", actual) == 0 && actual == Bytes({'a', 'X', 'c'}));
    STRATA_EXPECT(reopened.Shutdown() == 0 && reopened.CanExit());
}

}

/**
 * @brief Run each case in a separate test-owned volume.
 * @return Zero if every write, read and reclamation check succeeded.
 */
int main() {
    auto root = std::filesystem::temp_directory_path() /
                ("strata-groups-" + std::to_string(std::random_device{}()));
    STRATA_EXPECT(std::filesystem::create_directory(root));
    Metadata(root / "metadata");
    Names(root / "names");
    Overlay(root / "sparse", 0);
    Overlay(root / "dense", Options::default_cache_bytes_);
    Interleaved(root / "multi-hot", Options::default_cache_bytes_);
    Interleaved(root / "multi-cold", 0);
    Budget(root / "budget");
    Pressure(root / "pressure-sparse", 0);
    Pressure(root / "pressure-hot", 256 * 1024);
    Aliases(root / "aliases-sparse", 0);
    Aliases(root / "aliases-hot", 256 * 1024);
    StreamRetry(root / "stream");
#ifndef STRATA_NO_CACHE
    Window(root / "window");
#ifndef STRATA_NO_HISTORY
    DescriptorAliases(root / "descriptors");
#endif
#endif
    Cells(root / "cells");
    Alternating(root / "alternating");
    Reclamation(root / "gc");
    Concurrent(root / "concurrent");
    Shutdown(root / "shutdown");
    STRATA_EXPECT(std::filesystem::remove_all(root) > 0);
    return 0;
}
