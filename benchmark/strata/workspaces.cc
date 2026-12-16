/**
 * @file workspaces.cc
 * @brief Cross-workspace isolation, concurrent history changes and permanent removal.
 */

#include <components/strata/fs/container.h>
#include <components/strata/fs/dev-cxx.h>
#include <components/strata/fs/engine.h>
#include <components/strata/fs/workspace-catalog.h>
#include <components/strata/platform/mount-tree.h>

#include <fcntl.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <functional>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <numeric>
#include <random>
#include <thread>

namespace {

using namespace XOS::Strata;
using Dev::Status;
using Dev::Workspace;
using Dev::WorkspaceVolume;
using Bytes = std::vector<unsigned char>;
using Id    = std::int64_t;

/**
 * @brief Stop at the first incorrect status or byte mismatch.
 * @param valid Expected invariant.
 * @param line Source location.
 */
void Check(bool valid, int line) {
    if (!valid) {
        std::fprintf(stderr, "Workspace isolation failed at line %d, errno %d\n", line, errno);
        std::abort();
    }
}

#define STRATA_CHECK(expr) Check((expr), __LINE__)
#define STRATA_OK(expr) STRATA_CHECK((expr) == Status::SUCCESS)

/**
 * @brief Exercise exact thresholds and competing grants without allocating the simulated volume.
 */
void CacheTiers() {
    /*
     * Check every switch at byte precision and keep the legacy default
     * independent of the writeback and metadata settings.
     */
    constexpr Id kFirst = 10LL << 30, kSecond = 50LL << 30;
    constexpr Id kSmall = 128LL << 20, kMedium = 256LL << 20, kLarge = 512LL << 20;
    static_assert(Options::CacheBudget(0) == kSmall);
    static_assert(Options::CacheBudget(kFirst - 1) == kSmall);
    static_assert(Options::CacheBudget(kFirst) == kSmall);
    static_assert(Options::CacheBudget(kFirst + 1) == kMedium);
    static_assert(Options::CacheBudget(kSecond - 1) == kMedium);
    static_assert(Options::CacheBudget(kSecond) == kMedium);
    static_assert(Options::CacheBudget(kSecond + 1) == kLarge);
    static_assert(Options::CacheBudget(1LL << 50, INT64_MAX) == kLarge);
    static_assert(Options::CacheBudget(kSecond + 1, 0) == 0);
    static_assert(Options::CacheBudget(kSecond + 1, 1 << 20) == 1 << 20);
    static_assert(Options{}.writeback_bytes_ == kSmall);

#ifndef STRATA_NO_CACHE
    /*
     * A standalone writer retains its bytes until the next safe boundary.
     * The sentinel also verifies that reducing the grant cannot discard a dirty image.
     */
    Detail::Engine first, second;
    first.ResizeCache(kSecond + 1);
    STRATA_CHECK(first.CacheLimit() == kLarge);
    first.buffered_.files_.front().image_ = Bytes{11, 31, 71};
    first.buffered_.pending_              = true;
    first.ResizeCache(kFirst);
    STRATA_CHECK(first.ReduceCache(first.cache_budget_) == 0);
    STRATA_CHECK(first.buffered_.files_.front().image_ == Bytes({11, 31, 71}));
    first.buffered_.pending_ = false;
    STRATA_CHECK(first.ReduceCache(first.cache_budget_) == kLarge - kSmall);
    STRATA_CHECK(first.CacheLimit() == kSmall);
    STRATA_CHECK(first.ReduceCache(0) == kSmall);

    /*
     * Use the production worker with no database attached. Grants are
     * accounting only. A pending member must delay reclamation without
     * blocking a clean member or requiring a second pressure notification.
     */
    Detail::WorkspaceCatalog owner;
    Detail::WorkGroup        group(owner);
    group.Reset(Options::default_cache_bytes_);
    STRATA_CHECK(group.Budget() == kSmall && !group.Reserved());
    STRATA_CHECK(group.Claim(first, kLarge) == kSmall);
    group.Resize(kFirst + 1);
    STRATA_CHECK(group.Budget() == kMedium && group.Reserved() == kSmall);
    STRATA_CHECK(group.Claim(first, kLarge) == kMedium);
    group.Resize(kSecond + 1);
    STRATA_CHECK(group.Claim(second, kLarge) == kMedium);
    STRATA_CHECK(group.Reserved() == kLarge);
    first.buffered_.pending_ = true;
    group.Add(first);
    group.Add(second);
    STRATA_CHECK(group.Start() == 0);
    group.Resize(kFirst);
    STRATA_CHECK(group.Budget() == kSmall);
    const auto waitFor = [&](Id expected) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (group.Reserved() != expected && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        STRATA_CHECK(group.Reserved() == expected);
    };
    waitFor(kMedium + kSmall / 2);
    first.buffered_.pending_ = false;
    waitFor(kSmall);
    group.Remove(first);
    group.Remove(second);
    STRATA_CHECK(!group.Reserved());
    std::puts("cache tiers 128/256/512 MiB, delayed shrink and competing grants passed");
#endif
}

#if !defined(_WIN32) && !defined(STRATA_NO_CACHE)
/**
 * @brief Ten files of 512 independent pages form a 320 MiB decoded working set.
 */
constexpr std::size_t kFiles = 10, kPages = 512, kSpan = 65536, kRead = 4096;

/**
 * @brief Give every 4 KiB interval its own marker at both ends.
 * @param output Writable interval of kRead bytes.
 * @param index Global interval number across all ten files.
 */
void MarkBlock(unsigned char* output, std::size_t index) {
    std::fill_n(output, kRead, static_cast<unsigned char>(index % 251 + 1));
    for (unsigned i = 0; i < 4; ++i) {
        output[i] = output[kRead - i - 1] = static_cast<unsigned char>(index >> (i * 8));
    }
}

/**
 * @brief Check a new random permutation and a different slice on the second pass.
 * @param work Reopened session with cold application caches.
 * @param budget Observed content ceiling in bytes.
 */
void ReadWorkingSet(Workspace& work, Id budget) {
    /*
     * Each descriptor remains open through both permutations. Each request
     * visits exactly one page and compares the entire returned interval.
     */
    auto& volume = work.Native();
    int   handles[kFiles];
    for (std::size_t i = 0; i < kFiles; ++i) {
        handles[i] = volume.Open("/set-" + std::to_string(i), O_RDONLY);
        STRATA_CHECK(handles[i] >= 0);
    }
    std::vector<std::size_t> order(kFiles * kPages);
    std::iota(order.begin(), order.end(), 0);
    std::mt19937 random(6321);
    Bytes        output(kRead), expected(kRead);
    for (std::size_t pass = 0; pass < 2; ++pass) {
        std::shuffle(order.begin(), order.end(), random);
        Detail::Profile profile;
        Detail::current_profile = &profile;
        for (auto page : order) {
            const auto offset = page % kPages * kSpan + pass * kRead;
            MarkBlock(expected.data(), page * (kSpan / kRead) + pass);
            STRATA_CHECK(
                volume.Pread(handles[page / kPages], output.data(), kRead, offset) ==
                static_cast<Id>(kRead));
            STRATA_CHECK(output == expected);
        }
        Detail::current_profile = nullptr;
#ifndef STRATA_NO_PERF
        /*
         * The entire set fits only in the largest tier. No fresh content
         * fetch should be required there despite the changed byte offsets.
         */
        if (pass && budget == Options::max_cache_bytes_) {
            STRATA_CHECK(profile.read_bytes_ == 0);
        }
        STRATA_CHECK(pass || profile.read_bytes_ > 0);
        std::printf(
            "working-set budget=%lld pass=%zu pages=%zu fetches=%llu bytes=%llu\n",
            static_cast<long long>(budget),
            pass + 1,
            order.size(),
            static_cast<unsigned long long>(profile.reads_),
            static_cast<unsigned long long>(profile.read_bytes_));
#endif
    }
    for (auto fd : handles) {
        STRATA_CHECK(!volume.Close(fd));
    }
}

/**
 * @brief Exercise a real packed LOG root with a sparse test-only content tail.
 * @param path Fresh temporary container on a sparse-capable host filesystem.
 * @details This simulates the address span of a large volume. It does not populate
 * the gap with live files and is unsuitable for measuring throughput or disk savings.
 */
void SparseTiers(const std::filesystem::path& path) {
    /*
     * Keep a real live file and a retained view below every temporary tail.
     * No background task may recycle test-only gaps during the experiment.
     */
    Options options;
    options.gc_interval_ms_ = 0;
    const Bytes anchor{21, 3, 17};
    Id          snapshot = 0;
    {
        Workspace work;
        STRATA_OK(work.Open(path, options));
        STRATA_OK(work.WriteFile("/anchor", anchor));
        Bytes file(kPages * kSpan);
        for (std::size_t i = 0; i < kFiles; ++i) {
            for (std::size_t pos = 0; pos < file.size(); pos += kRead) {
                MarkBlock(file.data() + pos, (i * file.size() + pos) / kRead);
            }
            STRATA_OK(work.WriteFile("/set-" + std::to_string(i), file));
        }
        STRATA_OK(work.CreateVersion(snapshot));
        STRATA_OK(work.Shutdown());
    }

    /*
     * Publish just the last byte of the M4 arena. The layout reserves
     * metadata before the content, so account for its physical prefix.
     */
    constexpr Id kFirst = 10LL << 30, kSecond = 50LL << 30;
    for (Id length : {kFirst, kFirst + 1, kSecond, kSecond + 1, kFirst + 1, kFirst}) {
        const auto expected = Options::CacheBudget(length);
        {
            Detail::Engine engine;
            engine.Init(path, options);
            STRATA_CHECK(!engine.db_.error_ && engine.options_.packed_log_);
            auto&      host   = Detail::Backing(engine.db_);
            const auto prefix = host.Position(false, length) - length;
            const auto tail   = length - prefix;
            STRATA_CHECK(host.Position(false, tail - 1) + 1 == length);
            STRATA_CHECK(engine.Run([&] {
                STRATA_CHECK(engine.Begin());
                unsigned char marker = 31;
                STRATA_CHECK(host.Transfer(false, true, &marker, 1, tail - 1) == SQLITE_OK);
                engine.tail_ = tail;
                engine.Finish();
                return 0;
            }) == 0);
            STRATA_CHECK(engine.CacheLimit() == expected);
            STRATA_CHECK(host.CommittedSize(engine.committed_tail_) == length);
        }
        /*
         * Reopen through the public API. The stored policy must still be
         * automatic after crossing each boundary in both directions.
         */
        Workspace work;
        STRATA_OK(work.Open(path, options));
        Id budget = 0;
        STRATA_OK(work.GetCacheBudget(budget));
        STRATA_CHECK(budget == expected);
        STRATA_CHECK(std::filesystem::file_size(path) == static_cast<std::uintmax_t>(length));
        Options stored;
        STRATA_OK(work.GetSettings(stored));
        STRATA_CHECK(stored.cache_bytes_ == Options::default_cache_bytes_);
        Bytes live, past;
        STRATA_OK(work.ReadFile("/anchor", live));
        STRATA_OK(work.At(snapshot).ReadFile("/anchor", past));
        STRATA_CHECK(live == anchor && past == anchor);
        ReadWorkingSet(work, budget);
        STRATA_OK(work.Shutdown());
        std::printf(
            "sparse host=%lld budget=%lld reopen+history=pass\n",
            static_cast<long long>(length),
            static_cast<long long>(budget));
    }
}
#endif

/**
 * @brief Verify recovery and distinguish sparse logical bytes from committed host bytes.
 * @param path New standalone volume used only by this test.
 */
void CachePolicy(const std::filesystem::path& path) {
    /*
     * A 60 GiB hole must not promote a small host file. The configured
     * policy also has to survive a close and a reopen with different options.
     */
    const Bytes bytes{13, 27, 42};
    for (int i = 0; i < 2; ++i) {
        Workspace work;
        Options   options;
        options.cache_bytes_ = i ? 0 : Options::default_cache_bytes_;
        STRATA_OK(work.Open(path, options));
        if (!i) {
            STRATA_OK(work.WriteFile("/sparse", bytes));
            STRATA_OK(work.Truncate("/sparse", 60LL << 30));
            STRATA_OK(work.Flush());
        }
        Id limit = -1;
        STRATA_OK(work.GetCacheBudget(limit));
#ifdef STRATA_NO_CACHE
        STRATA_CHECK(!limit);
#else
        STRATA_CHECK(limit == Options::default_cache_bytes_);
#endif
        STRATA_CHECK(std::filesystem::file_size(path) < (10LL << 30));
        STRATA_OK(work.Truncate("/sparse", bytes.size()));
        Bytes output;
        STRATA_OK(work.ReadFile("/sparse", output));
        STRATA_CHECK(output == bytes);
        STRATA_OK(work.Truncate("/sparse", 60LL << 30));
        STRATA_OK(work.Shutdown());
    }
}

/**
 * @brief Verify every byte under the same path in both workspaces.
 * @param workspace Open workspace.
 * @param expected Complete independent image.
 */
void Expect(Workspace& workspace, const Bytes& expected) {
    Bytes bytes;
    STRATA_OK(workspace.ReadFile("/same", bytes));
    STRATA_CHECK(bytes == expected);
}

/**
 * @brief Exercise independent branch graphs and a binary collision at the same path.
 * @param work Open workspace with its own baseline.
 * @param seed Distinct byte pattern for this workspace.
 * @param original Complete baseline after the first version.
 * @param first Receives the first version.
 */
void Branches(Workspace& work, unsigned seed, Bytes& original, Id& first) {
    std::mt19937 random(seed);
    original.resize((3U << 20) + 51);
    std::generate(
        original.begin(), original.end(), [&] { return static_cast<unsigned char>(random()); });
    STRATA_OK(work.WriteFile("/same", original));
    STRATA_OK(work.CreateVersion(first, "initial"));
    STRATA_OK(work.ForkBranch("left"));
    STRATA_OK(work.ForkBranch("right"));
    Id   second = 0, third = 0;
    auto edited = original;
    edited[37] ^= 1;
    STRATA_OK(work.CheckoutBranch("left"));
    STRATA_OK(work.WriteFile("/same", edited));
    STRATA_OK(work.CreateVersion(second));
    auto incoming = original;
    incoming[37] ^= 2;
    STRATA_OK(work.CheckoutBranch("right"));
    STRATA_OK(work.WriteFile("/same", incoming));
    STRATA_OK(work.CreateVersion(third));
    BranchResult result;
    STRATA_CHECK(work.MergeBranch("left", "right", result) == Status::CONFLICT);
    BranchOptions policy{
        .expected_        = second,
        .expected_source_ = third,
        .choices_         = {{"/same", Resolution::KEEP_BOTH, "/incoming"}}};
    STRATA_OK(work.MergeBranch("left", "right", result, policy));
    STRATA_OK(work.CheckoutBranch("left"));
    Expect(work, edited);
    Bytes copy;
    STRATA_OK(work.ReadFile("/incoming", copy));
    STRATA_CHECK(copy == incoming);
    STRATA_CHECK(work.Native().ReadFileVersion("/same", first, copy) == 0 && copy == original);
    STRATA_OK(work.Rollback(first));
    Expect(work, original);
    STRATA_OK(work.TriggerGc());
    STRATA_OK(work.WaitForGc());
    STRATA_CHECK(work.Native().VerifyStorage() == 0);
}

/**
 * @brief Saturate a single shared allowance and verify every workspace before and after collection.
 * @param path New physical test file.
 */
void Shared(const std::filesystem::path& path) {
    constexpr Id    budget = 2 << 20;
    WorkspaceVolume volume;
    STRATA_CHECK(volume.Open(path, -1) == Status::INVALID_ARGUMENT);
    STRATA_OK(Dev::OpenWorkspaceVolume(volume, path, budget, 1 << 20));
#ifndef STRATA_NO_CACHE
    STRATA_CHECK(volume.CacheBudget() == budget);
#endif
    constexpr int count = 8;
    Options       options;
    options.metadata_checkpoint_bytes_ = 1;
    Workspace   children[count];
    std::thread writers[count];
    for (int i = 0; i < count; ++i) {
        STRATA_OK(Dev::CreateWorkspace(volume, std::to_string(i), children[i].Native(), options));
        writers[i] = std::thread([&, i] {
            Bytes bytes(1 << 20, static_cast<unsigned char>(i + 1));
            STRATA_OK(children[i].WriteFile("/same", bytes));
            Id snapshot = 0;
            STRATA_OK(children[i].CreateVersion(snapshot));
            for (int j = 0; j < 20; ++j) {
                bytes[j] += 1;
                STRATA_OK(children[i].WriteFile("/same", bytes));
                Expect(children[i], bytes);
                STRATA_CHECK(volume.CacheReserved() <= budget);
                STRATA_CHECK(volume.MetadataCacheReserved() <= (1 << 20));
            }
            STRATA_OK(children[i].Rollback(snapshot));
        });
    }
    for (int i = 0; i < 20; ++i) {
        STRATA_OK(Dev::TriggerGc(volume));
        STRATA_OK(Dev::WaitForMaintenance(volume));
    }
    for (auto& writer : writers) {
        writer.join();
    }
    STRATA_OK(Dev::TriggerMaintenance(volume));
    STRATA_OK(Dev::WaitForGc(volume));
    for (int i = 0; i < count; ++i) {
        Id limit = -1;
        STRATA_OK(children[i].GetCacheBudget(limit));
        STRATA_CHECK(limit == volume.CacheBudget());
        Expect(children[i], Bytes(1 << 20, static_cast<unsigned char>(i + 1)));
        STRATA_CHECK(children[i].Native().VerifyStorage() == 0);
    }
#ifndef STRATA_NO_CACHE
    STRATA_CHECK(volume.CacheReserved() > 0);
#endif
    STRATA_CHECK(volume.CacheReserved() <= budget);
    STRATA_CHECK(volume.MetadataCacheReserved() == (1 << 20));
    std::printf(
        "shared children=%d content=%lld pages=%lld concurrent_gc=20\n",
        count,
        static_cast<long long>(volume.CacheReserved()),
        static_cast<long long>(volume.MetadataCacheReserved()));
    for (auto& child : children) {
        STRATA_OK(child.Shutdown());
    }
    STRATA_CHECK(volume.CacheReserved() == 0);
    STRATA_OK(volume.Shutdown());
    STRATA_CHECK(volume.MetadataCacheReserved() == 0);
    STRATA_OK(volume.Open(path, 0, 0));
    STRATA_CHECK(!volume.CacheBudget());
    Volume child;
    STRATA_OK(Dev::OpenWorkspace(volume, "0", child));
    Bytes copy;
    STRATA_CHECK(child.ReadFile("/same", copy) == 0 && copy == Bytes(1 << 20, 1));
    STRATA_CHECK(volume.CacheReserved() == 0);
    STRATA_CHECK(volume.MetadataCacheReserved() == 0);
    STRATA_CHECK(child.Shutdown() == 0);
    STRATA_OK(volume.Shutdown());
}

/**
 * @brief Exercise a partial final extent, a retired interior slot and a growing dense stream.
 * @param path Fresh physical test file.
 */
void Tail(const std::filesystem::path& path) {
    /*
     * A small file must not pay for a full one-MiB physical mapping. Reopen
     * with an extra uncommitted suffix and require the exact published end.
     */
    constexpr Id    budget = 12 << 20;
    const Bytes     small(6731, 0x8a);
    WorkspaceVolume volume;
    STRATA_OK(volume.Open(path, budget));
    Workspace first;
    STRATA_OK(volume.CreateWorkspace("first", first));
    STRATA_OK(first.WriteFile("/same", small));
    Id base = 0;
    STRATA_OK(first.CreateVersion(base));
    STRATA_OK(first.Shutdown());
    STRATA_OK(volume.Shutdown());
    const auto committed = std::filesystem::file_size(path);
    STRATA_CHECK(committed < (1U << 20));
    {
        std::ofstream     output(path, std::ios::binary | std::ios::app);
        const std::string extra(131071, 'x');
        output.write(extra.data(), extra.size());
        output.close();
        STRATA_CHECK(output.good());
    }
    STRATA_OK(volume.Open(path, budget));
    STRATA_CHECK(std::filesystem::file_size(path) == committed);
    Workspace held, temporary, anchor;
    STRATA_OK(volume.OpenWorkspace("first", held));
    Expect(held, small);
    STRATA_OK(volume.CreateWorkspace("temp", temporary));
    STRATA_OK(temporary.WriteFile("/same", Bytes(49071, 0xe3)));
    STRATA_OK(temporary.Shutdown());
    STRATA_OK(volume.CreateWorkspace("anchor", anchor));
    STRATA_OK(anchor.WriteFile("/same", small));
    STRATA_OK(anchor.Flush());
    STRATA_OK(volume.DeleteWorkspace("temp"));

    /*
     * The second stream crosses the reservation threshold, then appends to
     * a flushed power-of-two prefix. Keep the first snapshot throughout.
     */
    Workspace writer;
    STRATA_OK(volume.CreateWorkspace("temp", writer));
    Bytes        image((8U << 20) + 4099);
    std::mt19937 random(880173);
    std::generate(image.begin(), image.end(), [&] { return static_cast<unsigned char>(random()); });
    auto&     native = writer.Native();
    const int fd     = native.Open("/same", O_CREAT | O_RDWR);
    STRATA_CHECK(fd >= 0);
    constexpr int chunk  = 65536;
    constexpr int prefix = 8 << 20;
    for (int offset = 0; offset < prefix; offset += chunk) {
        STRATA_CHECK(native.Write(fd, image.data() + offset, chunk) == chunk);
        STRATA_CHECK(volume.CacheReserved() <= budget);
    }
    STRATA_OK(writer.Flush());
    Id revision = 0;
    STRATA_OK(writer.CreateVersion(revision));
    STRATA_CHECK(native.Write(fd, image.data() + prefix, 4099) == 4099);
    STRATA_CHECK(native.Close(fd) == 0);
    STRATA_OK(writer.Flush());
    Expect(writer, image);
    STRATA_CHECK(volume.CacheReserved() <= budget);
    STRATA_OK(writer.Shutdown());
    STRATA_OK(anchor.Shutdown());
    STRATA_OK(held.Shutdown());
    STRATA_OK(volume.Shutdown());

    /*
     * Verify all live bytes and both snapshot histories without decoded caches.
     */
    STRATA_OK(volume.Open(path, 0, 0));
    STRATA_CHECK(!volume.CacheBudget());
    Workspace recovered, peer, survivor;
    STRATA_OK(volume.OpenWorkspace("temp", recovered));
    STRATA_OK(volume.OpenWorkspace("first", peer));
    STRATA_OK(volume.OpenWorkspace("anchor", survivor));
    Expect(recovered, image);
    Expect(peer, small);
    Expect(survivor, small);
    Bytes copy;
    STRATA_CHECK(peer.Native().ReadFileVersion("/same", base, copy) == 0 && copy == small);
    image.resize(prefix);
    STRATA_CHECK(recovered.Native().ReadFileVersion("/same", revision, copy) == 0 && copy == image);
    STRATA_OK(recovered.Rollback(revision));
    Expect(recovered, image);
    STRATA_OK(recovered.VerifyStorage());
    STRATA_OK(recovered.Shutdown());
    STRATA_OK(peer.Shutdown());
    STRATA_OK(survivor.Shutdown());
    STRATA_OK(volume.Shutdown());
}

/**
 * @brief Verify a separately created WS02 fixture before and after a WS03 writer is installed.
 * @param path Private WS02 volume containing the unmodified SQLite source in /data.
 * @param original Source used when preparing the fixture.
 */
void Compatibility(const std::filesystem::path& path, const std::filesystem::path& original) {
    std::ifstream source(original, std::ios::binary);
    Bytes         expected(std::filesystem::file_size(original));
    source.read(reinterpret_cast<char*>(expected.data()), expected.size());
    STRATA_CHECK(source.good());
    WorkspaceVolume volume;
    STRATA_OK(volume.Open(path));
    Workspace current;
    STRATA_OK(volume.OpenWorkspace("model", current));
    Bytes copy;
    STRATA_OK(current.ReadFile("/data", copy));
    STRATA_CHECK(copy == expected);
    STRATA_OK(current.WriteFile("/same", expected));
    STRATA_OK(current.Shutdown());
    STRATA_OK(volume.Shutdown());
    STRATA_OK(volume.Open(path));
    Workspace recovered;
    STRATA_OK(volume.OpenWorkspace("model", recovered));
    Expect(recovered, expected);
    STRATA_OK(recovered.VerifyStorage());
    STRATA_OK(recovered.Shutdown());
    STRATA_OK(volume.Shutdown());
}

/**
 * @brief Exercise root routing with an existing API handle and a lazily opened sibling.
 * @param path Fresh physical container.
 */
void Routes(const std::filesystem::path& path) {
    WorkspaceVolume volume;
    Workspace       left;
    STRATA_OK(volume.Open(path));
    {
        Platform::MountTree tree(nullptr);
        STRATA_CHECK(tree.Bind(volume) == 0);
        STRATA_CHECK(volume.Shutdown() == Status::BUSY);
        Version root, current;
        STRATA_CHECK(tree.Stat("/", root) == 0 && (root.mode_ & 0777) == 0555);
        std::vector<std::string> names;
        STRATA_CHECK(tree.Readdir("/", names) == 0 && names.empty());
        STRATA_OK(volume.CreateWorkspace("a", left));
        STRATA_OK(volume.CreateWorkspace("b"));
        STRATA_OK(volume.CreateWorkspace("unused"));
        STRATA_CHECK(tree.Stat("/unused", current) == 0);
        STRATA_OK(volume.DeleteWorkspace("unused"));
        STRATA_CHECK(tree.Stat("/", current) == 0 && current.version_ > root.version_);
        STRATA_CHECK(tree.Mkdir("/new") < 0 && errno == EROFS);
        STRATA_CHECK(tree.Rmdir("/a") < 0 && errno == EROFS);
        STRATA_CHECK(tree.Unlink("/b/") < 0 && errno == EROFS);
        STRATA_CHECK(tree.Rename("/a", "/other") < 0 && errno == EROFS);
        STRATA_CHECK(tree.Open("/a", O_CREAT | O_RDWR) < 0 && errno == EROFS);
        STRATA_CHECK(tree.Open("/a/../b/x", O_CREAT | O_RDWR) < 0 && errno == EINVAL);
        STRATA_CHECK(tree.Open("/a//x", O_CREAT | O_RDWR) < 0 && errno == EINVAL);
        STRATA_CHECK(tree.Rename("/a/x", "/b/x") < 0 && errno == EXDEV);
        const auto directory = tree.Open("/", O_RDONLY);
        STRATA_CHECK(
            directory >= 0 && tree.Fstat(directory, current) == 0 && current.identity_ == 1);
        STRATA_CHECK(tree.Close(directory) == 0);
        const auto a = tree.Open("/a/x", O_CREAT | O_RDWR);
        const auto b = tree.Open("/b/x", O_CREAT | O_RDWR);
        STRATA_CHECK(a >= 0 && b >= 0 && a != b);
        STRATA_CHECK(left.Shutdown() == Status::BUSY);
        STRATA_CHECK(tree.Pwrite(a, "one", 3, 0) == 3 && tree.Write(b, "two", 3) == 3);
        STRATA_CHECK(tree.Fstat(a, root) == 0 && tree.Stat("/b/x", current) == 0);
        STRATA_CHECK(root.identity_ != current.identity_);
        STRATA_OK(volume.RenameWorkspace("a", "renamed"));
        STRATA_CHECK(tree.Stat("/a/x", current) < 0 && errno == ENOENT);
        STRATA_CHECK(tree.Rename("/renamed/x", "/renamed/y") == 0);
        std::string name;
        STRATA_CHECK(tree.Path(a, name) == 0 && name == "/renamed/y");
        STRATA_CHECK(
            tree.Readdir("/", names) == 0 && (names == std::vector<std::string>{"b", "renamed"}));
        char buffer[3];
        STRATA_CHECK(tree.Pread(b, buffer, 3, 0) == 3 && std::string_view(buffer, 3) == "two");
        STRATA_CHECK(tree.Close(a) == 0 && tree.Close(b) == 0);
        STRATA_CHECK(tree.Close(a) < 0 && errno == EBADF);
        STRATA_CHECK(tree.Flush() == 0);
        Bytes data;
        STRATA_OK(left.ReadFile("/y", data));
        STRATA_CHECK(data == Bytes({'o', 'n', 'e'}));
    }
    STRATA_OK(left.Shutdown());
    STRATA_OK(volume.DeleteWorkspace("b"));
    STRATA_OK(volume.Shutdown());
}

/**
 * @brief Test names, concurrent sessions, recycling and legacy format separation.
 * @param root Test directory with no user data.
 */
void Exercise(const std::filesystem::path& root) {
    const auto path = root / "multi";
    Bytes      first, second;
    Id         a = 0, b = 0;
    {
        WorkspaceVolume volume;
        Workspace       left, right, other;
        STRATA_OK(volume.Open(path));
        STRATA_CHECK(volume.CreateWorkspace("../bad") == Status::INVALID_ARGUMENT);
        STRATA_CHECK(volume.OpenWorkspace("left", other) == Status::NOT_FOUND);
        Options invalid;
        invalid.page_size_ = 13;
        STRATA_CHECK(volume.CreateWorkspace("invalid", invalid) == Status::INVALID_ARGUMENT);
        STRATA_OK(volume.CreateWorkspace("left", left));
        STRATA_OK(volume.CreateWorkspace("right", right));
        STRATA_CHECK(volume.CreateWorkspace("left") == Status::ALREADY_EXISTS);
        STRATA_CHECK(volume.OpenWorkspace("left", other) == Status::BUSY);
        STRATA_CHECK(volume.Shutdown() == Status::BUSY);
        STRATA_CHECK(volume.RenameWorkspace("left", "right") == Status::ALREADY_EXISTS);
        STRATA_CHECK(volume.DeleteWorkspace("right") == Status::BUSY);
        STRATA_OK(left.SetRetention(11));
        STRATA_OK(right.SetRetention(18));

        std::thread writer([&] { Branches(left, 109, first, a); });
        STRATA_OK(volume.RenameWorkspace("left", "docs"));
        Branches(right, 305, second, b);
        writer.join();
        Expect(left, first);
        Expect(right, second);
        STRATA_OK(left.Shutdown());
        STRATA_OK(right.Shutdown());
        STRATA_OK(volume.Shutdown());
    }
    {
        Workspace wrong;
        STRATA_CHECK(wrong.Open(path) != Status::SUCCESS);
    }
    {
        WorkspaceVolume volume;
        Workspace       docs, right;
        STRATA_OK(volume.Open(path));
        std::vector<std::string> names;
        STRATA_OK(volume.ListWorkspaces(names));
        STRATA_CHECK((names == std::vector<std::string>{"docs", "right"}));
        STRATA_OK(volume.OpenWorkspace("docs", docs));
        STRATA_OK(volume.OpenWorkspace("right", right));
        Id limit = 0;
        STRATA_OK(docs.GetRetention(limit));
        STRATA_CHECK(limit == 11);
        STRATA_OK(right.GetRetention(limit));
        STRATA_CHECK(limit == 18);
        Expect(docs, first);
        Expect(right, second);
        STRATA_OK(right.CheckoutBranch("left"));
        STRATA_OK(docs.Shutdown());
        STRATA_OK(volume.DeleteWorkspace("docs"));
        STRATA_CHECK(volume.DeleteWorkspace("docs") == Status::NOT_FOUND);
        STRATA_OK(right.Rollback(b));
        Expect(right, second);
        STRATA_OK(volume.ListWorkspaces(names));
        STRATA_CHECK((names == std::vector<std::string>{"right"}));
        Workspace fresh;
        STRATA_OK(volume.CreateWorkspace("docs", fresh));
        std::vector<Snapshot> versions;
        STRATA_OK(fresh.GetVersions(versions));
        STRATA_CHECK(versions.empty());
        Bytes copy;
        STRATA_CHECK(fresh.ReadFile("/same", copy) == Status::NOT_FOUND);
        STRATA_CHECK(fresh.Native().ReadFileVersion("/same", a, copy) < 0);
        STRATA_OK(fresh.WriteFile("/same", "fresh"));
        STRATA_OK(fresh.Shutdown());
        STRATA_OK(right.Shutdown());
        STRATA_OK(volume.Shutdown());
    }

    Workspace survivor;
    {
        WorkspaceVolume volume;
        STRATA_OK(volume.Open(path));
        STRATA_OK(volume.OpenWorkspace("right", survivor));
        STRATA_OK(volume.DeleteWorkspace("docs"));
    }
    Expect(survivor, second);
    STRATA_OK(survivor.Shutdown());
    {
        WorkspaceVolume volume;
        STRATA_OK(volume.Open(path));
        std::vector<std::string> names;
        STRATA_OK(volume.ListWorkspaces(names));
        STRATA_CHECK((names == std::vector<std::string>{"right"}));
        STRATA_OK(volume.Shutdown());
    }
    STRATA_CHECK(
        std::distance(
            std::filesystem::directory_iterator(root), std::filesystem::directory_iterator{}) == 1);
    Workspace legacy;
    STRATA_OK(legacy.Open(root / "legacy"));
    STRATA_OK(legacy.WriteFile("/same", first));
    STRATA_OK(legacy.Shutdown());
    WorkspaceVolume wrong;
    STRATA_CHECK(wrong.Open(root / "legacy") != Status::SUCCESS);
    Workspace reopened;
    STRATA_OK(reopened.Open(root / "legacy"));
    Expect(reopened, first);
    STRATA_OK(reopened.Shutdown());
}

/**
 * @brief Resume a partially discarded large segment and then move multiple smaller pages.
 * @param path Fresh physical file.
 */
void Slices(const std::filesystem::path& path) {
    /*
     * One large segment contains far more leaves than a single pass can visit.
     * No automatic timer may hide an oversize request in this test.
     */
    Options options;
    options.page_size_      = 4096;
    options.block_size_     = 16 << 20;
    options.compression_    = 0;
    options.gc_interval_ms_ = 0;
    WorkspaceVolume directory;
    STRATA_CHECK(directory.Open(path, 0, 0, -1) == Status::INVALID_ARGUMENT);
    STRATA_OK(directory.Open(path, 0, 0, 0));
    Bytes        large(12 << 20), keep((1 << 20) + 11), actual;
    std::mt19937 random(87013);
    for (auto* data : {&large, &keep}) {
        std::generate(
            data->begin(), data->end(), [&] { return static_cast<unsigned char>(random()); });
    }

    Workspace source;
    Id        old = 0, latest = 0;
    STRATA_OK(source.Create(directory, "slices", options));
    STRATA_OK(source.WriteFile("/bulk", large));
    STRATA_OK(source.WriteFile("/keep", keep));
    STRATA_OK(source.CreateVersion(old, "before removal"));
    STRATA_OK(source.RemoveFile("/bulk"));
    STRATA_OK(source.CreateVersion(latest, "after removal"));
    STRATA_OK(directory.TriggerMaintenance());
    STRATA_OK(directory.WaitForMaintenance());
    STRATA_OK(source.At(old).ReadFile("/bulk", actual));
    STRATA_CHECK(actual == large);
    STRATA_OK(source.SetRetention(1));

    /*
     * The first slice must leave both live bytes and a persistent resume key.
     * Reopening in the middle must never re-retire a removed leaf.
     */
    Space before, after;
    bool  more = false;
    STRATA_OK(source.GetUsage(before));
    STRATA_OK(source.Compact(more));
    STRATA_OK(source.GetUsage(after));
    STRATA_CHECK(more && after.payload_ < before.payload_ && after.payload_ > 4 * 1024 * 1024);
    STRATA_OK(source.VerifyStorage());
    STRATA_OK(source.Shutdown());
    STRATA_OK(directory.Shutdown());
    STRATA_OK(directory.Open(path, 0, 0, 0));
    Workspace resumed;
    STRATA_OK(resumed.Open(directory, "slices", options));
    unsigned slices = 1;
    while (more) {
        STRATA_CHECK(++slices <= 128);
        STRATA_OK(Dev::Compact(resumed.Native(), more));
        STRATA_OK(resumed.At(latest).ReadFile("/keep", actual));
        STRATA_CHECK(actual == keep);
        STRATA_OK(resumed.ReadFile("/keep", actual));
        STRATA_CHECK(actual == keep);
    }
    STRATA_OK(resumed.VerifyStorage());
    STRATA_OK(resumed.GetUsage(after));
    STRATA_CHECK(
        slices > 10 && after.holes_ == 0 && after.payload_ <= static_cast<Id>(keep.size()));
    STRATA_OK(resumed.Shutdown());
    STRATA_OK(directory.Shutdown());
    std::printf("discards-and-moves=%u partial-reopen=pass\n", slices);
}

/**
 * @brief Keep two streams open during automatic reclamation and concurrent manual requests.
 * @param path Fresh host volume.
 */
void Online(const std::filesystem::path& path) {
    /*
     * Zero cache grants force repeated positional reads through the extent map.
     * With two active streams the native fast path can outlive the directory lock.
     */
    WorkspaceVolume directory;
    STRATA_OK(directory.Open(path, 0, 0, 0));
    Workspace    retired, survivor, peer;
    Bytes        bytes((5 << 20) + 411);
    std::mt19937 random(77156);
    std::generate(bytes.begin(), bytes.end(), [&] { return static_cast<unsigned char>(random()); });
    STRATA_OK(retired.Create(directory, "retired"));
    STRATA_OK(retired.WriteFile("/original", bytes));
    STRATA_OK(retired.Shutdown());
    STRATA_OK(survivor.Create(directory, "survivor"));
    STRATA_OK(survivor.WriteFile("/same", bytes));
    Id version = 0;
    STRATA_OK(survivor.CreateVersion(version, "survivor"));
    STRATA_OK(peer.Create(directory, "peer"));
    STRATA_OK(peer.WriteFile("/same", "other"));
    STRATA_OK(peer.Flush());
    const auto initial = std::filesystem::file_size(path);
    STRATA_OK(directory.DeleteWorkspace("retired"));

    /*
     * Force a foreground read to race the first manual turn. Repeated posts
     * may join one another, but they must never overlap one physical move.
     */
    std::atomic<bool>     stop{false};
    std::atomic<unsigned> reads{0};
    auto                  reader = [&](Workspace& work) {
        const int fd = work.Native().Open("/same", O_RDONLY);
        STRATA_CHECK(fd >= 0);
        Bytes        actual(65536);
        std::mt19937 sequence(775);
        while (!stop.load(std::memory_order_acquire)) {
            const auto offset = sequence() % (bytes.size() - actual.size());
            STRATA_CHECK(
                work.Native().Pread(fd, actual.data(), actual.size(), offset) ==
                static_cast<Id>(actual.size()));
            STRATA_CHECK(std::equal(actual.begin(), actual.end(), bytes.begin() + offset));
            ++reads;
        }
        STRATA_CHECK(work.Native().Close(fd) == 0);
    };
    std::thread thread(reader, std::ref(survivor));
    while (!reads.load()) {
        std::this_thread::yield();
    }
    std::thread posters[4];
    for (auto& poster : posters) {
        poster = std::thread([&] {
            for (int i = 0; i < 16; ++i) {
                STRATA_OK(Dev::TriggerMaintenance(directory));
            }
            STRATA_OK(Dev::WaitForMaintenance(directory));
        });
    }
    for (auto& poster : posters) {
        poster.join();
    }
    stop.store(true, std::memory_order_release);
    thread.join();
    Expect(survivor, bytes);
    STRATA_OK(survivor.Shutdown());
    STRATA_OK(peer.Shutdown());
    STRATA_OK(directory.Shutdown());

    /*
     * Create a fresh earlier gap with a new tail, then use only the timer
     * on reopen. This avoids counting explicit collection as timer progress.
     */
    STRATA_OK(directory.Open(path, 0, 0, 0));
    bool more = true;
    for (unsigned i = 0; more; ++i) {
        STRATA_CHECK(i < 64);
        STRATA_OK(Dev::Compact(directory, more));
    }
    STRATA_CHECK(std::filesystem::file_size(path) < initial);
    Workspace gap, last;
    STRATA_OK(gap.Create(directory, "gap"));
    STRATA_OK(gap.WriteFile("/temp", bytes));
    STRATA_OK(gap.Shutdown());
    STRATA_OK(last.Create(directory, "last"));
    STRATA_OK(last.WriteFile("/same", "tail"));
    STRATA_OK(last.Shutdown());
    STRATA_OK(directory.DeleteWorkspace("gap"));
    STRATA_OK(directory.Shutdown());
    const auto peak = std::filesystem::file_size(path);
    STRATA_OK(directory.Open(path, 0, 0, 10));
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
    while (std::filesystem::file_size(path) >= peak) {
        STRATA_CHECK(std::chrono::steady_clock::now() < deadline);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    Workspace check, tail;
    STRATA_OK(check.Open(directory, "survivor"));
    STRATA_OK(tail.Open(directory, "last"));
    Bytes actual;
    STRATA_OK(check.At(version).ReadFile("/same", actual));
    STRATA_CHECK(actual == bytes);
    STRATA_OK(tail.ReadFile("/same", actual));
    STRATA_CHECK(actual == Bytes({'t', 'a', 'i', 'l'}));
    STRATA_OK(check.VerifyStorage());
    STRATA_OK(tail.VerifyStorage());
    STRATA_OK(check.Shutdown());
    STRATA_OK(tail.Shutdown());
    STRATA_OK(directory.Shutdown());
    std::printf("posted=64 online-reads=%u timer=pass\n", reads.load());
}

}

/**
 * @brief Use only a private temporary host container.
 * @return Zero after every durable and live comparison passes.
 */
int main() {
    const auto root = std::filesystem::temp_directory_path() /
                      ("strata-workspaces-" + std::to_string(std::random_device{}()));
    STRATA_CHECK(std::filesystem::create_directory(root));
    CacheTiers();
    Exercise(root);
    CachePolicy(root / "policy");
#if !defined(_WIN32) && !defined(STRATA_NO_CACHE)
    if (std::getenv("STRATA_TEST_SPARSE_TIERS")) {
        SparseTiers(root / "sparse-host");
    }
#endif
    Shared(root / "shared");
    Tail(root / "tail");
    Slices(root / "slices");
    Online(root / "online");
    if (const auto* fixture = std::getenv("STRATA_TEST_WS02")) {
        const auto* original = std::getenv("STRATA_TEST_ORIGINAL");
        STRATA_CHECK(original && std::filesystem::copy_file(fixture, root / "compat"));
        Compatibility(root / "compat", original);
    }
    Routes(root / "routes");
    STRATA_CHECK(std::filesystem::remove_all(root) > 0);
}
