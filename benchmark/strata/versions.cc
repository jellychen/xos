/**
 * @file versions.cc
 * @brief Exercise the public workspace, concurrent version catalog and collector APIs.
 */

#include "backend.h"

#include <components/strata/fs/dev.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <fstream>
#include <map>
#include <random>
#include <thread>

namespace {

using namespace XOS::Strata;
using Dev::Status;
using Bytes = std::vector<unsigned char>;

/**
 * @brief Report the specific failed invariant on any worker.
 * @param ok Required condition.
 * @param line Source line of the check.
 */
void Check(bool ok, int line) {
    if (!ok) {
        std::fprintf(stderr, "Version API failed at line %d, errno %d\n", line, errno);
        std::abort();
    }
}

#define STRATA_EXPECT(expr) Check((expr), __LINE__)

/**
 * @brief Check directory and file births independently of their byte-identical contents.
 * @param file Fresh test volume for checked snapshots and two cold opens.
 */
void DirectoryIdentity(const std::filesystem::path& file) {
    std::int64_t base = 0, rebuilt = 0, replaced = 0;
    const auto   options = TestOptions();
    const auto   create  = [](Volume& volume) {
        STRATA_EXPECT(volume.Mkdir("/parent/sub") == 0);
        const int fd = volume.Open("/parent/sub/in", O_CREAT | O_RDWR);
        STRATA_EXPECT(fd >= 0 && volume.Write(fd, "in", 2) == 2 && volume.Close(fd) == 0);
    };
    Volume initial;
    STRATA_EXPECT(initial.Attach(file, options) == 0 && initial.Mkdir("/parent") == 0);
    create(initial);
    STRATA_EXPECT(initial.CreateSnapshot(base) == 0);
    STRATA_EXPECT(initial.Batch([&](Volume& volume) {
        STRATA_EXPECT(volume.Unlink("/parent/sub/in") == 0);
        STRATA_EXPECT(volume.Rmdir("/parent/sub") == 0);
        create(volume);
        return 0;
    }) == 0);
    bool changed = false;
    STRATA_EXPECT(initial.HasChanges(changed) == 0 && changed);
    STRATA_EXPECT(initial.Flush() == 0 && initial.Shutdown() == 0);

    Volume volume;
    STRATA_EXPECT(volume.Attach(file, options) == 0);
    STRATA_EXPECT(volume.HasChanges(changed) == 0 && changed);
    STRATA_EXPECT(volume.CreateSnapshot(rebuilt) == 0 && rebuilt > base);
    STRATA_EXPECT(volume.HasChanges(changed) == 0 && !changed);
    const int fd = volume.Open("/parent/sub/in", O_RDWR);
    STRATA_EXPECT(fd >= 0 && volume.Pwrite(fd, "in", 2, 0) == 2 && volume.Close(fd) == 0);
    std::int64_t unchanged = -1;
    STRATA_EXPECT(volume.CreateSnapshot(unchanged) < 0 && errno == EALREADY && unchanged == -1);
    STRATA_EXPECT(volume.Unlink("/parent/sub/in") == 0);
    const int next = volume.Open("/parent/sub/in", O_CREAT | O_EXCL | O_RDWR);
    STRATA_EXPECT(next >= 0 && volume.Write(next, "in", 2) == 2 && volume.Close(next) == 0);
    STRATA_EXPECT(volume.HasChanges(changed) == 0 && changed);
    STRATA_EXPECT(volume.CreateSnapshot(replaced) == 0 && replaced > rebuilt);
    STRATA_EXPECT(volume.Flush() == 0 && volume.Shutdown() == 0);

    Volume reader;
    STRATA_EXPECT(reader.Attach(file, options) == 0);
    Version original, replacement;
    STRATA_EXPECT(reader.StatVersion("/parent/sub", base, original) == 0);
    STRATA_EXPECT(reader.StatVersion("/parent/sub", rebuilt, replacement) == 0);
    STRATA_EXPECT(
        original.identity_ && replacement.identity_ && original.identity_ != replacement.identity_);
    const std::vector<std::string> expected{"/parent/sub", "/parent/sub/in"};
    std::vector<std::string>       paths;
    STRATA_EXPECT(reader.Diff(base, rebuilt, paths) == 0 && paths == expected);
    STRATA_EXPECT(reader.Diff(rebuilt, base, paths) == 0 && paths == expected);
    bool more = true;
    STRATA_EXPECT(
        reader.PreviewDiff(base, rebuilt, paths, more) == 0 && !more && paths == expected);
    const std::vector<std::string> onlyFile{"/parent/sub/in"};
    STRATA_EXPECT(reader.Diff(rebuilt, replaced, paths) == 0 && paths == onlyFile);
    STRATA_EXPECT(reader.Diff(replaced, rebuilt, paths) == 0 && paths == onlyFile);
    Version first, second, third;
    STRATA_EXPECT(reader.StatVersion("/parent/sub/in", base, first) == 0);
    STRATA_EXPECT(reader.StatVersion("/parent/sub/in", rebuilt, second) == 0);
    STRATA_EXPECT(reader.StatVersion("/parent/sub/in", replaced, third) == 0);
    STRATA_EXPECT(first.identity_ && second.identity_ && third.identity_);
    STRATA_EXPECT(
        first.identity_ != second.identity_ && second.identity_ != third.identity_ &&
        first.identity_ != third.identity_);
    for (const auto id : {base, rebuilt, replaced, rebuilt}) {
        STRATA_EXPECT(reader.Rollback(id) == 0 && reader.HasChanges(changed) == 0 && !changed);
        Version selected;
        STRATA_EXPECT(reader.Stat("/parent/sub", selected) == 0);
        STRATA_EXPECT(selected.identity_ == (id == base ? original : replacement).identity_);
        STRATA_EXPECT(reader.Stat("/parent/sub/in", selected) == 0);
        const auto& child = id == base ? first : id == rebuilt ? second : third;
        STRATA_EXPECT(selected.identity_ == child.identity_);
        Bytes image;
        STRATA_EXPECT(reader.ReadFile("/parent/sub/in", image) == 0);
        STRATA_EXPECT(image.size() == 2 && image[0] == 'i' && image[1] == 'n');
    }
    STRATA_EXPECT(reader.VerifyStorage() == 0 && reader.Shutdown() == 0);
}

/**
 * @brief Reject identical views and resolve file identities through historical renames.
 * @param root Private host directory for the volume and exported copy.
 */
void ExportTest(const std::filesystem::path& root) {
    auto              path   = root / "history";
    auto              output = root / "export";
    std::int64_t      first = 0, second = 0, unchanged = 71;
    Bytes             data(1048576 + 71, 42);
    const std::string message = "保存原件\n导出前的版本";
    {
        Volume volume;
        STRATA_EXPECT(volume.Attach(path, TestOptions()) == 0);
        STRATA_EXPECT(Dev::CreateVersion(volume, unchanged) == Status::NO_CHANGES);
        int fd = volume.Open("/old", O_CREAT | O_RDWR);
        STRATA_EXPECT(fd >= 0 && volume.Write(fd, data.data(), data.size()) == 1048647);
        STRATA_EXPECT(
            Dev::CreateVersion(volume, first, "bad", std::string(kSnapshotMessageBytes + 1, 'x')) ==
            Status::INVALID_ARGUMENT);
        STRATA_EXPECT(
            Dev::CreateVersion(volume, first, "bad", std::string("a\0b", 3)) ==
            Status::INVALID_ARGUMENT);
        STRATA_EXPECT(
            first == 0 && Dev::CreateVersion(volume, first, "first", message) == Status::SUCCESS);
        STRATA_EXPECT(volume.Pwrite(fd, data.data(), 1, 0) == 1);
        STRATA_EXPECT(Dev::CreateVersion(volume, unchanged) == Status::NO_CHANGES);
        STRATA_EXPECT(volume.Pwrite(fd, "q", 1, 0) == 1 && volume.Flush() == 0);
        STRATA_EXPECT(volume.Pwrite(fd, data.data(), 1, 0) == 1);
        STRATA_EXPECT(volume.Mkdir("/temporary") == 0 && volume.Rmdir("/temporary") == 0);
        STRATA_EXPECT(Dev::CreateVersion(volume, unchanged, "ignored") == Status::NO_CHANGES);
        STRATA_EXPECT(unchanged == 71);
        STRATA_EXPECT(volume.Rename("/old", "/new") == 0 && volume.Pwrite(fd, "z", 1, 0) == 1);
        STRATA_EXPECT(Dev::CreateVersion(volume, second, "renamed") == Status::SUCCESS);
        STRATA_EXPECT(volume.Close(fd) == 0);

        std::vector<FileVersion> history;
        STRATA_EXPECT(Dev::GetFileHistory(volume, "/new", history) == Status::SUCCESS);
        STRATA_EXPECT(
            history.size() == 2 && history[1].path_ == "/old" && history[0].path_ == "/new");
        STRATA_EXPECT(
            history[1].snapshot_.message_ == message && history[0].snapshot_.message_.empty());
        char        byte   = 0;
        std::size_t copied = 0;
        STRATA_EXPECT(
            Dev::ReadFileVersion(volume, history[0], &byte, 1, 0, copied) == Status::SUCCESS);
        STRATA_EXPECT(copied == 1 && byte == 'z');
        STRATA_EXPECT(Dev::ExportFileVersion(volume, history[1], output) == Status::SUCCESS);
        STRATA_EXPECT(Dev::ExportFileVersion(volume, history[0], output) == Status::ALREADY_EXISTS);
        std::ifstream input(output, std::ios::binary);
        Bytes         bytes(data.size());
        STRATA_EXPECT(
            input.read(reinterpret_cast<char*>(bytes.data()), bytes.size()) && bytes == data);
        STRATA_EXPECT(input.peek() == EOF);
        STRATA_EXPECT(Dev::Rollback(volume, first) == Status::SUCCESS);
    }
    Volume volume;
    STRATA_EXPECT(volume.Attach(path, TestOptions()) == 0);
    STRATA_EXPECT(Dev::CreateVersion(volume, unchanged) == Status::NO_CHANGES);
    std::vector<Snapshot> saved;
    STRATA_EXPECT(Dev::GetVersions(volume, saved) == Status::SUCCESS && saved.size() == 2);
    STRATA_EXPECT(saved[1].label_ == "first" && saved[1].message_ == message);
    Bytes reopened;
    STRATA_EXPECT(volume.ReadFile("/old", reopened) == 0 && reopened == data);
    STRATA_EXPECT(Dev::Rollback(volume, second) == Status::SUCCESS);
    STRATA_EXPECT(volume.Unlink("/new") == 0);
    std::vector<FileVersion> versions;
    STRATA_EXPECT(
        Dev::GetFileHistory(volume, "/new", versions) == Status::SUCCESS && versions.size() == 2);
    STRATA_EXPECT(Dev::SetRetention(volume, 1) == Status::SUCCESS);
    STRATA_EXPECT(
        Dev::ExportFileVersion(volume, versions[1], root / "expired") == Status::NOT_FOUND);
    STRATA_EXPECT(!std::filesystem::exists(root / "expired"));
}

/**
 * @brief Confirm bounded retention, concurrent catalog publication and manual compaction.
 * @param file Fresh volume path.
 */
void RetentionTest(const std::filesystem::path& file) {
    Options options         = TestOptions();
    options.retention_      = 68;
    options.compression_    = 0;
    options.gc_interval_ms_ = 0;
    std::vector<Snapshot> versions;
    {
        Volume volume;
        STRATA_EXPECT(volume.Attach(file, options) == 0);
        STRATA_EXPECT(Dev::SetRetention(volume, 0) == Status::INVALID_ARGUMENT);
        int fd = volume.Open("/file", O_CREAT | O_RDWR);
        STRATA_EXPECT(fd >= 0);
        Bytes        data(65536);
        std::int64_t id = 0;
        for (int i = 1; i <= 68; ++i) {
            std::fill(data.begin(), data.end(), i);
            STRATA_EXPECT(volume.Pwrite(fd, data.data(), data.size(), 0) == 65536);
            STRATA_EXPECT(Dev::CreateVersion(volume, id, std::to_string(i)) == Status::SUCCESS);
        }
        STRATA_EXPECT(
            Dev::GetVersions(volume, versions) == Status::SUCCESS && versions.size() == 68);
        auto oldest = versions.back().version_;
        STRATA_EXPECT(Dev::SetRetention(volume, 64) == Status::SUCCESS);
        STRATA_EXPECT(
            Dev::GetVersions(volume, versions) == Status::SUCCESS && versions.size() == 64);
        STRATA_EXPECT(versions.front().label_ == "68" && versions.back().label_ == "5");
        STRATA_EXPECT(Dev::Rollback(volume, oldest) == Status::NOT_FOUND);
        Space before, after;
        STRATA_EXPECT(volume.Usage(before) == 0 && before.holes_ == 4 * 65536);
        STRATA_EXPECT(
            Dev::TriggerGc(volume) == Status::SUCCESS && Dev::WaitForGc(volume) == Status::SUCCESS);
        STRATA_EXPECT(
            volume.Usage(after) == 0 && after.content_end_ < before.content_end_ && !after.holes_);
        for (const auto& item : versions) {
            STRATA_EXPECT(
                volume.PreadVersion("/file", item.version_, data.data(), data.size(), 0) == 65536);
            auto expected = std::atoi(item.label_.c_str());
            STRATA_EXPECT(
                std::all_of(data.begin(), data.end(), [&](auto b) { return b == expected; }));
        }

        /*
         * Racing creation of the same state must produce exactly one new version.
         */
        STRATA_EXPECT(volume.Pwrite(fd, "x", 1, 0) == 1 && volume.Close(fd) == 0);
        std::atomic<unsigned>    successes{0};
        std::vector<std::thread> workers;
        for (int i = 0; i < 6; ++i) {
            workers.emplace_back([&] {
                std::int64_t version = 0;
                auto         result  = Dev::CreateVersion(volume, version, "race");
                STRATA_EXPECT(result == Status::SUCCESS || result == Status::NO_CHANGES);
                if (result == Status::SUCCESS) {
                    successes.fetch_add(1, std::memory_order_relaxed);
                }
            });
        }
        for (auto& worker : workers) {
            worker.join();
        }
        STRATA_EXPECT(successes == 1);
        workers.clear();

        /*
         * Exercise coalescing, reader pins and publication while a writer prunes
         * versions and restores complete workspaces. Each thread owns its outputs.
         */
        std::atomic<bool> start{false}, stop{false};
        for (int i = 0; i < 4; ++i) {
            workers.emplace_back([&] {
                std::vector<Snapshot> current;
                start.wait(false, std::memory_order_acquire);
                unsigned pass = 0;
                do {
                    STRATA_EXPECT(Dev::GetVersions(volume, current) == Status::SUCCESS);
                    STRATA_EXPECT(current.size() >= 48 && current.size() <= 64);
                    for (std::size_t j = 1; j < current.size(); ++j) {
                        STRATA_EXPECT(current[j - 1].version_ > current[j].version_);
                    }
                    if (pass++ % 128 == 0) {
                        STRATA_EXPECT(Dev::TriggerGc(volume) == Status::SUCCESS);
                    }
                } while (!stop.load(std::memory_order_acquire) || pass < 256);
                STRATA_EXPECT(Dev::WaitForGc(volume) == Status::SUCCESS);
            });
        }
        start.store(true, std::memory_order_release);
        start.notify_all();
        for (int i = 0; i < 8; ++i) {
            STRATA_EXPECT(Dev::SetRetention(volume, 62 - 2 * i) == Status::SUCCESS);
            STRATA_EXPECT(Dev::Rollback(volume, versions.front().version_) == Status::SUCCESS);
            STRATA_EXPECT(volume.Mkdir("/name-" + std::to_string(i)) == 0);
            STRATA_EXPECT(Dev::CreateVersion(volume, id) == Status::SUCCESS);
        }
        stop.store(true, std::memory_order_release);
        for (auto& worker : workers) {
            worker.join();
        }
    }
    Volume reopened;
    STRATA_EXPECT(
        reopened.Attach(file, TestOptions()) == 0 && reopened.Settings(options) == 0 &&
        options.retention_ == 48);
    STRATA_EXPECT(Dev::GetVersions(reopened, versions) == Status::SUCCESS && versions.size() == 48);
}

/**
 * @brief Independent path-to-bytes oracle for history, sparse overwrites and branching.
 */
using Image = std::map<std::string, Bytes>;

/**
 * @brief Validate both positive and negative paths, including EOF for every retained file.
 * @param volume Live or just reopened volume.
 * @param expected Complete independent workspace image.
 * @param id Snapshot selector, or zero for the current workspace.
 */
void CheckImage(Volume& volume, const Image& expected, std::int64_t id) {
    std::vector<std::string> names, actual;
    for (const auto& [path, content] : expected) {
        names.push_back(path.substr(1));
        Bytes bytes;
        if (id) {
            /*
             * Request one extra byte to catch a stale suffix after truncation.
             */
            bytes.resize(content.size() + 1);
            STRATA_EXPECT(
                volume.PreadVersion(path, id, bytes.data(), bytes.size(), 0) ==
                static_cast<std::int64_t>(content.size()));
            bytes.resize(content.size());
        } else {
            STRATA_EXPECT(volume.ReadFile(path, bytes) == 0);
        }
        if (bytes != content) {
            const auto first =
                std::mismatch(bytes.begin(), bytes.end(), content.begin(), content.end());
            std::fprintf(
                stderr,
                "Mismatch path=%s version=%lld first=%td actual=%zu expected=%zu\n",
                path.c_str(),
                static_cast<long long>(id),
                first.first - bytes.begin(),
                bytes.size(),
                content.size());
            STRATA_EXPECT(false);
        }
    }
    STRATA_EXPECT((id ? volume.ReaddirVersion("/", id, actual) : volume.Readdir("/", actual)) == 0);
    STRATA_EXPECT(actual == names);
    for (int i = 0; i < 8; ++i) {
        const auto path = "/case-" + std::to_string(i);
        Version    info;
        if (!expected.contains(path)) {
            STRATA_EXPECT(
                (id ? volume.StatVersion(path, id, info) : volume.Stat(path, info)) < 0 &&
                errno == ENOENT);
        }
    }
}

/**
 * @brief Compare the indexed snapshot diff to complete independent endpoint bytes.
 * @param volume Open subject under test.
 * @param left Older retained workspace.
 * @param right Newer retained workspace, possibly equal to left.
 */
void CheckDiff(
    Volume&                               volume,
    const std::pair<std::int64_t, Image>& left,
    const std::pair<std::int64_t, Image>& right) {
    std::vector<std::string> expected, paths;
    for (const auto& [name, content] : left.second) {
        if (!right.second.contains(name) || right.second.at(name) != content) {
            expected.push_back(name);
        }
    }
    for (const auto& [name, content] : right.second) {
        if (!left.second.contains(name)) {
            expected.push_back(name);
        }
    }
    std::sort(expected.begin(), expected.end());
    STRATA_EXPECT(Dev::DiffVersions(volume, left.first, right.first, paths) == Status::SUCCESS);
    STRATA_EXPECT(expected == paths);
    STRATA_EXPECT(Dev::DiffVersions(volume, right.first, left.first, paths) == Status::SUCCESS);
    STRATA_EXPECT(expected == paths);
}

/**
 * @brief Clone a historical file, expire the original and verify independence after collection.
 * @param file Isolated host path.
 */
void CloneTest(const std::filesystem::path& file) {
    auto options            = TestOptions();
    options.gc_interval_ms_ = 0;
    options.compression_    = 0;
    options.block_size_     = 131072;
    options.cache_bytes_    = 131072;
    Bytes        original(480000);
    std::mt19937 random(4711);
    std::generate(original.begin(), original.end(), random);
    Volume volume;
    STRATA_EXPECT(volume.Attach(file, options) == 0);
    auto fd = volume.Open("/source", O_CREAT | O_RDWR);
    STRATA_EXPECT(
        fd >= 0 && volume.Write(fd, original.data(), original.size()) == 480000 &&
        volume.Close(fd) == 0);
    std::int64_t first = 0, second = 0;
    STRATA_EXPECT(volume.CreateSnapshot(first) == 0);
    STRATA_EXPECT(volume.Unlink("/source") == 0 && volume.Flush() == 0);

    /*
     * Neither historical cloning nor a live clone should duplicate payload bytes.
     */
    Space before, after;
    STRATA_EXPECT(volume.Usage(before) == 0);
    STRATA_EXPECT(Dev::CloneFile(volume, "/source", "/copy", first) == Status::SUCCESS);
    STRATA_EXPECT(Dev::CloneFile(volume, "/copy", "/peer") == Status::SUCCESS);
    STRATA_EXPECT(Dev::CloneFile(volume, "/copy", "/peer") == Status::ALREADY_EXISTS);
    STRATA_EXPECT(volume.Usage(after) == 0 && before.payload_ == after.payload_);
    Version a, b;
    STRATA_EXPECT(
        volume.Stat("/copy", a) == 0 && volume.Stat("/peer", b) == 0 && a.identity_ != b.identity_);

    /*
     * A later short overlap must invalidate a previous full-range patch hit.
     * Also read a disjoint range directly from the last committed sparse run.
     */
    auto changed = original;
    fd           = volume.Open("/copy", O_RDWR);
    STRATA_EXPECT(fd >= 0);
    for (int i = 0; i < 24; ++i) {
        const auto start = i == 0 ? 0 : i == 1 ? 131072 : 13 + i * 23;
        const auto size  = i < 2 ? 4096 : 100;
        std::fill_n(changed.data() + start, size, static_cast<unsigned char>(i));
        STRATA_EXPECT(volume.Pwrite(fd, changed.data() + start, size, start) == size);
    }
    STRATA_EXPECT(volume.Flush() == 0);
    Bytes slice(4096);
    for (int offset : {131072, 0, 65520}) {
        STRATA_EXPECT(volume.Pread(fd, slice.data(), slice.size(), offset) == 4096);
        STRATA_EXPECT(std::equal(slice.begin(), slice.end(), changed.begin() + offset));
    }
    STRATA_EXPECT(volume.Close(fd) == 0);
    STRATA_EXPECT(volume.CreateSnapshot(second) == 0);
    std::vector<std::string>       differences;
    const std::vector<std::string> expected{"/copy", "/peer", "/source"};
    STRATA_EXPECT(volume.Diff(first, second, differences) == 0 && differences == expected);
    STRATA_EXPECT(volume.SetRetention(1) == 0 && volume.Compact() == 0);
    STRATA_EXPECT(
        volume.Diff(first, second, differences) < 0 && errno == ENOENT && differences.empty());
    STRATA_EXPECT(volume.Shutdown() == 0);
    Volume reopened;
    Bytes  data;
    STRATA_EXPECT(reopened.Attach(file, options) == 0);
    STRATA_EXPECT(reopened.ReadFile("/peer", data) == 0 && data == original);
    STRATA_EXPECT(reopened.ReadFile("/copy", data) == 0 && data == changed);
}

/**
 * @brief Branch from arbitrary retained views and verify every file after GC and reopen.
 * @param file Fresh private host file, never shared with a mounted volume.
 * @param cache Enable both full-image and page caching.
 * @param seed Repeatable operation and byte stream.
 * @param rounds Number of independently reopened generations.
 */
void BranchTest(const std::filesystem::path& file, bool cache, unsigned seed, int rounds) {
    /*
     * Exercise multiple segment boundaries and frequent independent LOG tables.
     */
    auto options                       = TestOptions();
    options.gc_interval_ms_            = 0;
    options.writeback_interval_ms_     = 0;
    options.retention_                 = 5;
    options.page_size_                 = 8192;
    options.block_size_                = 32768;
    options.cache_bytes_               = cache ? 32768 : 0;
    options.metadata_checkpoint_bytes_ = 32768;
    std::mt19937                               random(seed);
    std::deque<std::pair<std::int64_t, Image>> history;
    Image                                      live;
    for (int round = 0; round < rounds; ++round) {
        std::fprintf(stderr, "branch seed=%u cache=%d round=%d\n", seed, cache, round);
        Volume volume;
        STRATA_EXPECT(volume.Attach(file, options) == 0);
        CheckImage(volume, live, 0);

        /*
         * Switch in both directions and reject a duplicate version at every selection.
         * An aborted projection must not expose names, data or stale cache entries.
         */
        if (history.size() > 1 && round % 3 != 1) {
            for (int step = 0; step < 3; ++step) {
                const auto& [id, saved] = history
                    [step == 0   ? 0
                     : step == 1 ? history.size() - 1
                                 : random() % history.size()];
                STRATA_EXPECT(volume.Rollback(id) == 0);
                live = saved;
                CheckImage(volume, live, 0);
                std::int64_t rejected = -1;
                STRATA_EXPECT(
                    volume.CreateSnapshot(rejected) < 0 && errno == EALREADY && rejected == -1);
            }
        }
        if (!live.empty() && round % 4 == 2) {
            STRATA_EXPECT(volume.Batch([&](Volume& batch) {
                const auto& path = live.begin()->first;
                STRATA_EXPECT(batch.Truncate(path, 9) == 0);
                STRATA_EXPECT(batch.Rename(path, "/cancelled") == 0);
                return -1;
            }) < 0 && errno == ECANCELED);
            CheckImage(volume, live, 0);
        }

        /*
         * Recreate one path and mix sparse writes, holes, overlapping patches and deletion.
         * The unique final byte forces one real change even on a restored older branch.
         */
        const auto name = "/case-" + std::to_string(round % 5);
        STRATA_EXPECT(volume.Batch([&](Volume& batch) {
            /*
             * Alternate overwrite, same-name recreation and rename over a destination.
             */
            if (round % 3 == 0 && live.erase(name)) {
                STRATA_EXPECT(batch.Unlink(name) == 0);
            }
            const auto source = "/case-" + std::to_string((round + 1) % 5);
            if (round % 3 == 1 && live.contains(source)) {
                STRATA_EXPECT(batch.Rename(source, name) == 0);
                live[name] = std::move(live.at(source));
                live.erase(source);
            }
            const bool create = !live.contains(name);
            auto&      image  = live[name];
            int        fd     = batch.Open(name, create ? O_CREAT | O_EXCL | O_RDWR : O_RDWR);
            STRATA_EXPECT(fd >= 0);
            for (int patch = 0; patch < 9; ++patch) {
                const auto start = random() % 80000;
                Bytes      bytes(1 + random() % 9000);
                std::generate(bytes.begin(), bytes.end(), random);
                STRATA_EXPECT(
                    batch.Pwrite(fd, bytes.data(), bytes.size(), start) ==
                    static_cast<std::int64_t>(bytes.size()));
                image.resize(std::max<std::size_t>(image.size(), start + bytes.size()));
                std::copy(bytes.begin(), bytes.end(), image.begin() + start);
                if (patch % 3 == 1) {
                    image.resize(random() % 76000);
                    STRATA_EXPECT(batch.Ftruncate(fd, image.size()) == 0);
                }
            }
            const auto drop = "/case-" + std::to_string((round + 2) % 5);
            if (round % 2 && live.erase(drop)) {
                STRATA_EXPECT(batch.Unlink(drop) == 0);
            }
            return batch.Close(fd);
        }) == 0);

        /*
         * Leave the last overlapping write buffered when snapshot publication begins.
         */
        int   fd    = volume.Open(name, O_RDWR);
        auto& image = live[name];
        image.resize(std::max<std::size_t>(image.size(), 66000));
        std::fill_n(image.data() + 65527, 473, static_cast<unsigned char>(round + 1));
        STRATA_EXPECT(fd >= 0 && volume.Pwrite(fd, image.data() + 65527, 473, 65527) == 473);
        std::int64_t current = 0;
        STRATA_EXPECT(volume.CreateSnapshot(current, std::to_string(round)) == 0);
        STRATA_EXPECT(volume.Close(fd) == 0);
        history.emplace_back(current, live);
        if (history.size() > static_cast<std::size_t>(options.retention_)) {
            history.pop_front();
        }

        /*
         * Exercise retention changes and interleave a worker request with historical reads.
         */
        if (round % 9 == 8) {
            options.retention_ = 2 + random() % 6;
            STRATA_EXPECT(volume.SetRetention(options.retention_) == 0);
            while (history.size() > static_cast<std::size_t>(options.retention_)) {
                const auto expired = history.front().first;
                history.pop_front();
                STRATA_EXPECT(volume.Rollback(expired) < 0 && errno == ENOENT);
            }
        }
        STRATA_EXPECT(volume.TriggerMaintenance() == 0);
        std::vector<Snapshot> views;
        STRATA_EXPECT(volume.Snapshots(views) == 0 && views.size() == history.size());
        CheckDiff(volume, history.front(), history.back());
        for (std::size_t i = 0; i < history.size(); ++i) {
            const auto& [id, saved] = history[i];
            STRATA_EXPECT(views[views.size() - 1 - i].version_ == id);
            CheckImage(volume, saved, id);
        }
        STRATA_EXPECT(volume.WaitForMaintenance() == 0);
        if (round % 11 == 10) {
            STRATA_EXPECT(volume.Compact() == 0);
        }
        CheckImage(volume, live, 0);
        STRATA_EXPECT(Dev::VerifyStorage(volume) == Status::SUCCESS);
        if (round % 2) {
            STRATA_EXPECT(volume.Rollback(history.front().first) == 0);
            live = history.front().second;
        }
        STRATA_EXPECT(volume.Shutdown() == 0);
    }
}

/**
 * @brief Check grouped hashes against cold scalar decoding, cache boundaries and torn payloads.
 * @param file Disposable volume owned exclusively by this test.
 */
void StreamTest(const std::filesystem::path& file) {
    constexpr std::int64_t kSpan   = 8195;
    auto                   options = TestOptions();
    options.page_size_             = kSpan;
    options.block_size_            = 5 * kSpan;
    options.cache_bytes_           = 9 * kSpan;
    options.compression_           = 0;
    options.gc_interval_ms_        = 0;
    std::mt19937 random(6275);
    Bytes        data(19 * kSpan), patch(8 * kSpan);
    auto         next = [&] { return static_cast<unsigned char>(1 + random() % 255); };
    std::generate(data.begin(), data.end(), next);
    std::generate(patch.begin(), patch.end(), next);
    data[13 * kSpan - 1] = 0;
    std::int64_t before = 0, after = 0;
    {
        Volume volume;
        STRATA_EXPECT(volume.Attach(file, options) == 0);
        for (const char* path : {"/short", "/long"}) {
            const auto count = path[1] == 's' ? 8 * kSpan : 19 * kSpan;
            int        fd    = volume.Open(path, O_CREAT | O_RDWR);
            STRATA_EXPECT(fd >= 0 && volume.Write(fd, data.data(), count) == count);
            STRATA_EXPECT(volume.Close(fd) == 0);
        }
        STRATA_EXPECT(volume.CreateSnapshot(before) == 0);
        STRATA_EXPECT(volume.VerifyStorage() == 0 && volume.Shutdown() == 0);
    }
    auto expected = data;
    {
        Volume volume;
        STRATA_EXPECT(volume.Attach(file, options) == 0);
        int fd = volume.Open("/long", O_RDWR);
        STRATA_EXPECT(
            fd >= 0 && volume.Pwrite(fd, patch.data(), patch.size(), 6 * kSpan) == 8 * kSpan);
        std::copy(patch.begin(), patch.end(), expected.begin() + 6 * kSpan);
        STRATA_EXPECT(volume.Flush() == 0);
        Bytes actual(data.size());
        STRATA_EXPECT(
            volume.Pread(fd, actual.data(), actual.size(), 0) == 19 * kSpan && actual == expected);

        /*
         * One page of patch accounting fits next to the eight-page range.
         * Split an edit at its left edge, and overlap inside and beyond it.
         */
        for (auto offset : {6 * kSpan - 3, 7 * kSpan, 7 * kSpan + 2, 14 * kSpan - 1}) {
            STRATA_EXPECT(volume.Pwrite(fd, "changed", 7, offset) == 7);
            std::copy_n("changed", 7, expected.begin() + offset);
        }
        STRATA_EXPECT(volume.Flush() == 0);
        STRATA_EXPECT(
            volume.Pread(fd, actual.data(), actual.size(), 0) == 19 * kSpan && actual == expected);

        /*
         * Overlap the last page of a candidate group and then revisit an earlier
         * page. The source order no longer matches contiguous logical order.
         */
        STRATA_EXPECT(volume.Pwrite(fd, patch.data(), 4 * kSpan, 0) == 4 * kSpan);
        std::copy_n(patch.begin(), 4 * kSpan, expected.begin());
        for (auto offset : {4 * kSpan - 1, 2 * kSpan + 1}) {
            STRATA_EXPECT(volume.Pwrite(fd, "Q", 1, offset) == 1);
            expected[offset] = 'Q';
        }
        STRATA_EXPECT(volume.Close(fd) == 0 && volume.CreateSnapshot(after) == 0);
        STRATA_EXPECT(volume.VerifyStorage() == 0 && volume.Shutdown() == 0);
    }
    options.cache_bytes_ = 0;
    {
        Volume volume;
        STRATA_EXPECT(volume.Attach(file, options) == 0);
        Bytes actual;
        STRATA_EXPECT(volume.ReadFile("/long", actual) == 0 && actual == expected);
        STRATA_EXPECT(
            volume.Rollback(before) == 0 && volume.ReadFile("/long", actual) == 0 &&
            actual == data);
        STRATA_EXPECT(
            volume.Rollback(after) == 0 && volume.ReadFile("/long", actual) == 0 &&
            actual == expected);
        STRATA_EXPECT(volume.VerifyStorage() == 0 && volume.Shutdown() == 0);
    }

    /*
     * Damage a known historical page in the closed disposable volume. The
     * verifier must find it even if no current path reads the damaged bytes.
     */
    {
        std::fstream raw(file, std::ios::binary | std::ios::in | std::ios::out);
        Bytes        disk(static_cast<std::size_t>(std::filesystem::file_size(file)));
        STRATA_EXPECT(raw.read(reinterpret_cast<char*>(disk.data()), disk.size()).good());
        const auto start = data.begin() + 10 * kSpan;
        const auto hit   = std::search(disk.begin(), disk.end(), start, start + 32);
        STRATA_EXPECT(hit != disk.end());
        raw.seekp(hit - disk.begin());
        STRATA_EXPECT(raw.put(static_cast<char>(*hit ^ 1)).good());
    }
    Volume damaged;
    STRATA_EXPECT(damaged.Attach(file, options) == 0);
    STRATA_EXPECT(Dev::VerifyStorage(damaged) == Status::IO_ERROR);
}

/**
 * @brief Detect periodic collection without a manual trigger.
 * @param file Fresh private host path.
 */
void PeriodicTest(const std::filesystem::path& file) {
    Volume  volume;
    Options options         = TestOptions();
    options.gc_interval_ms_ = 40;
    options.compression_    = 0;
    STRATA_EXPECT(volume.Attach(file, options) == 0);
    Bytes data(65536, 1);
    for (const char* name : {"/first", "/last"}) {
        int fd = volume.Open(name, O_CREAT | O_RDWR);
        STRATA_EXPECT(fd >= 0 && volume.Write(fd, data.data(), data.size()) == 65536);
        STRATA_EXPECT(volume.Close(fd) == 0);
        data.front()++;
    }
    auto peak = std::filesystem::file_size(file);
    STRATA_EXPECT(volume.Unlink("/first") == 0);
    auto end = std::chrono::steady_clock::now() + std::chrono::seconds(8);
    while (std::filesystem::file_size(file) >= peak) {
        STRATA_EXPECT(std::chrono::steady_clock::now() < end);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    Bytes actual;
    data.front()--;
    STRATA_EXPECT(volume.ReadFile("/last", actual) == 0 && actual == data);
}

/**
 * @brief Mix interleaved reads and modifications with recovery of retained workspaces.
 * @param file Private path reused across all sessions of this timed run.
 * @param seconds Minimum continuous test duration, excluding the final reopen.
 * @param seed Deterministic choice of files, bytes, offsets, and branch points.
 * @param archive Nonzero requests this many generations without any retention eviction.
 */
void Soak(const std::filesystem::path& file, int seconds, unsigned seed, int archive) {
    using Clock  = std::chrono::steady_clock;
    auto options = TestOptions();
    if (!archive || !TestDefaults()) {
        options.page_size_                 = 8192;
        options.block_size_                = 32768;
        options.cache_bytes_               = 256 << 10;
        options.writeback_bytes_           = 384 << 10;
        options.writeback_interval_ms_     = 50;
        options.gc_interval_ms_            = 250;
        options.reclaim_segments_          = 3;
        options.metadata_checkpoint_bytes_ = 65536;
    }
    options.retention_ = archive ? archive : 12;
    std::mt19937                               random(seed);
    std::deque<std::pair<std::int64_t, Image>> history;
    Image                                      live;
    std::array<std::string, 8>                 names;
    std::array<int, 8>                         handles{};
    std::array<unsigned char, 8193>            patch{}, read{};
    std::uint64_t writes = 0, reads = 0, compared = 0, images = 0, changes = 0, restores = 0;
    int           round = 0, sessions = 0;
    for (int i = 0; i < 8; ++i) {
        names[i] = "/case-" + std::to_string(i);
    }
    auto verify = [&](Volume& volume, bool complete = true) {
        CheckImage(volume, live, 0);
        /*
         * Deep archives verify each new image, a rotating older image, and the
         * entire catalogue before and after the shuffled restoration pass.
         */
        if (!complete && archive > 512 && !history.empty()) {
            for (auto index : {history.size() - 1, history.size() / 2}) {
                const auto& [id, model] = history[index];
                CheckImage(volume, model, id);
                ++images;
                for (const auto& entry : model) {
                    compared += entry.second.size();
                }
            }
            return;
        }
        std::vector<Snapshot> views;
        STRATA_EXPECT(volume.Snapshots(views) == 0 && views.size() == history.size());
        for (std::size_t i = 0; i < history.size(); ++i) {
            const auto& [id, model] = history[i];
            STRATA_EXPECT(views[views.size() - 1 - i].version_ == id);
            CheckImage(volume, model, id);
            ++images;
            for (const auto& [name, bytes] : model) {
                compared += bytes.size();
            }
        }
    };

    /*
     * Keep both the independent images and the same volume across reopens.
     * The clock includes checkpoint, verification and collection work.
     */
    const auto start    = Clock::now();
    auto       progress = start;
    const auto deadline = start + std::chrono::seconds(seconds);
    const auto more     = [&] { return archive ? round < archive : Clock::now() < deadline; };
    do {
        Volume volume;
        STRATA_EXPECT(volume.Attach(file, options) == 0);
        ++sessions;
        verify(volume, false);
        for (int cycle = 0; cycle < 24 && more(); ++cycle) {
            if (history.size() >= 3 && random() % 3 == 0) {
                const auto& [id, saved] = history[random() % history.size()];
                STRATA_EXPECT(volume.Rollback(id) == 0);
                live = saved;
                ++restores;
                CheckImage(volume, live, 0);
            }
            for (int i = 0; i < 8; ++i) {
                const auto& name  = names[i];
                const bool  fresh = !live.contains(name);
                handles[i]        = volume.Open(name, fresh ? O_CREAT | O_RDWR | O_EXCL : O_RDWR);
                STRATA_EXPECT(handles[i] >= 0);
                if (fresh) {
                    auto& bytes = live[name];
                    bytes.resize(49152 + random() % 32768);
                    STRATA_EXPECT(volume.Ftruncate(handles[i], bytes.size()) == 0);
                    ++changes;
                }
            }
            for (int step = 0; step < 192; ++step) {
                /*
                 * Split writes at arbitrary page boundaries, extend files
                 * sparsely and read both overlap and untouched intervals.
                 */
                const auto i     = random() % names.size();
                auto&      bytes = live.at(names[i]);
                const auto pos   = step % 4 ? 4096 * (random() % 16) : random() % 80000;
                const auto size  = step % 4 ? 4096 : 1 + random() % patch.size();
                std::generate_n(patch.begin(), size, [&] { return random(); });
                STRATA_EXPECT(
                    volume.Pwrite(handles[i], patch.data(), size, pos) ==
                    static_cast<std::int64_t>(size));
                bytes.resize(std::max<std::size_t>(bytes.size(), pos + size));
                std::copy_n(patch.begin(), size, bytes.begin() + pos);
                ++writes;
                const auto  j      = step % 3 ? random() % names.size() : i;
                const auto& other  = live.at(names[j]);
                const auto  offset = step % 3 ? random() % (other.size() + 1024) : pos;
                const auto  count  = std::min<std::size_t>(
                    size, other.size() - std::min<std::size_t>(offset, other.size()));
                STRATA_EXPECT(
                    volume.Pread(handles[j], read.data(), size, offset) ==
                    static_cast<std::int64_t>(count));
                STRATA_EXPECT(
                    !count ||
                    std::equal(read.begin(), read.begin() + count, other.begin() + offset));
                ++reads;
                if (step == 67 || step == 135) {
                    const auto cut = random() % 3 ? random() % 64000 : 0;
                    STRATA_EXPECT(volume.Ftruncate(handles[i], cut) == 0);
                    bytes.resize(cut);
                    ++changes;
                }
                if (step == 100 && round % 3 == 0) {
                    STRATA_EXPECT(volume.TriggerMaintenance() == 0);
                }
            }
            STRATA_EXPECT(volume.Flush() == 0);
            for (auto handle : handles) {
                STRATA_EXPECT(volume.Close(handle) == 0);
            }
            const auto  index = random() % names.size();
            const auto& name  = names[index];
            if (round % 2 == 0) {
                STRATA_EXPECT(volume.Unlink(name) == 0);
                live.erase(name);
            } else {
                const auto& to = names[(index + 1) % names.size()];
                STRATA_EXPECT(volume.Rename(name, to) == 0);
                live[to] = std::move(live.at(name));
                live.erase(name);
            }
            ++changes;
            std::int64_t id = 0;
            if (archive) {
                /*
                 * A completed autosave records the document revision in its own
                 * file. Even a rollback to an old project creates distinct bytes.
                 */
                const std::string revision = "/revision.json";
                const auto        value    = "{\"revision\":" + std::to_string(round + 1) +
                                             ",\"writes\":" + std::to_string(writes) + "}\n";
                const int         fd       = volume.Open(revision, O_WRONLY | O_CREAT | O_TRUNC);
                STRATA_EXPECT(
                    fd >= 0 && volume.Write(fd, value.data(), value.size()) ==
                                   static_cast<std::int64_t>(value.size()));
                STRATA_EXPECT(volume.Close(fd) == 0);
                live[revision].assign(value.begin(), value.end());
            }
            STRATA_EXPECT(volume.CreateSnapshot(id, std::to_string(round)) == 0);
            if (archive && !history.empty()) {
                std::vector<std::string> diff;
                STRATA_EXPECT(volume.Diff(history.back().first, id, diff) == 0);
                STRATA_EXPECT(std::ranges::binary_search(diff, "/revision.json"));
                STRATA_EXPECT(std::ranges::any_of(diff, [](const auto& path) {
                    return path.starts_with("/case-");
                }));
            }
            history.emplace_back(id, live);
            if (history.size() > static_cast<std::size_t>(options.retention_)) {
                history.pop_front();
            }
            STRATA_EXPECT(volume.WaitForMaintenance() == 0);
            verify(volume, false);
            ++round;
            if (Clock::now() - progress >= std::chrono::seconds(15)) {
                progress = Clock::now();
                std::printf(
                    "progress %.3f %d %llu %llu %llu %llu\n",
                    std::chrono::duration<double>(progress - start).count(),
                    round,
                    static_cast<unsigned long long>(writes),
                    static_cast<unsigned long long>(reads),
                    static_cast<unsigned long long>(images),
                    static_cast<unsigned long long>(compared));
                std::fflush(stdout);
            }
        }
        STRATA_EXPECT(volume.VerifyStorage() == 0 && volume.Shutdown() == 0);
    } while (more());

    if (archive) {
        /*
         * Keep every generation, compact, then select all of them in
         * shuffled order on a fresh connection with empty process caches.
         */
        STRATA_EXPECT(history.size() == static_cast<std::size_t>(archive));
        {
            Volume compact;
            STRATA_EXPECT(compact.Attach(file, options) == 0 && compact.Compact() == 0);
            STRATA_EXPECT(compact.VerifyStorage() == 0 && compact.Shutdown() == 0);
        }
        std::vector<int> order;
        for (int i = 0; i < archive; ++i) {
            order.push_back(i);
        }
        std::shuffle(order.begin(), order.end(), random);
        Volume reader;
        STRATA_EXPECT(reader.Attach(file, options) == 0);
        verify(reader);
        for (int i : order) {
            const auto& [id, expected] = history[i];
            STRATA_EXPECT(reader.Rollback(id) == 0);
            CheckImage(reader, expected, 0);
            ++restores;
        }
        live = history[order.back()].second;
        STRATA_EXPECT(reader.VerifyStorage() == 0 && reader.Shutdown() == 0);
    }

    const auto elapsed = std::chrono::duration<double>(Clock::now() - start).count();
    Volume     reopened;
    STRATA_EXPECT(reopened.Attach(file, options) == 0);
    verify(reopened);
    STRATA_EXPECT(reopened.VerifyStorage() == 0 && reopened.Shutdown() == 0);
    std::printf(
        "verified seed %u seconds %.3f sessions %d snapshots %d writes %llu reads %llu "
        "changes %llu rollbacks %llu historical_images %llu historical_bytes %llu\n",
        seed,
        elapsed,
        sessions,
        round,
        static_cast<unsigned long long>(writes),
        static_cast<unsigned long long>(reads),
        static_cast<unsigned long long>(changes),
        static_cast<unsigned long long>(restores),
        static_cast<unsigned long long>(images),
        static_cast<unsigned long long>(compared));
}

}

/**
 * @brief Run public API checks in one isolated location.
 * @param argc Argument count including the executable name.
 * @param argv Optional seed and rounds, soak seconds seed, or archive generations seed.
 * @return Zero after all files have been verified.
 */
int main(int argc, char** argv) {
    const bool timed    = argc == 4 && std::string_view(argv[1]) == "soak";
    const bool archived = argc == 4 && std::string_view(argv[1]) == "archive";
    STRATA_EXPECT(argc == 1 || argc == 3 || timed || archived);
    const auto seed = argc == 3 ? static_cast<unsigned>(std::strtoul(argv[1], nullptr, 10)) : 497U;
    const int  rounds = argc == 3 ? std::atoi(argv[2]) : 32;
    STRATA_EXPECT(rounds > 0 && rounds <= 10000);
    auto root = std::filesystem::temp_directory_path() /
                ("strata-versions-" + std::to_string(std::random_device{}()));
    STRATA_EXPECT(std::filesystem::create_directory(root));
    if (timed || archived) {
        const int count = std::atoi(argv[2]);
        STRATA_EXPECT(count > 0 && count <= (timed ? 86400 : 2048));
        Soak(
            root / "soak",
            timed ? count : 0,
            static_cast<unsigned>(std::strtoul(argv[3], nullptr, 10)),
            archived ? count : 0);
        STRATA_EXPECT(std::filesystem::remove_all(root) > 0);
        return 0;
    }
    if (argc == 1) {
        ExportTest(root);
        DirectoryIdentity(root / "directory-identity");
        CloneTest(root / "clones");
        StreamTest(root / "stream");
        RetentionTest(root / "retention");
        PeriodicTest(root / "periodic");
    }
    BranchTest(root / "cached", true, seed, rounds);
    BranchTest(root / "uncached", false, seed, rounds);
    std::printf("Verified seed %u in %d reopened generations.\n", seed, 2 * rounds);
    STRATA_EXPECT(std::filesystem::remove_all(root) > 0);
    return 0;
}
