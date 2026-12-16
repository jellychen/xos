/**
 * @file tests.cc
 * @brief Validate volume invariants on private disposable files.
 */

#include "backend.h"

#include "../../components/strata/fs/dev.h"
#include "../../components/strata/fs/profile.h"
#include "../../components/strata/platform/mount.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <map>
#include <random>
#include <thread>

#include <fcntl.h>

#if defined(STRATA_TEST_FORK)
#include <sys/wait.h>
#include <unistd.h>
#endif

using namespace XOS::Strata;

namespace {

/**
 * @brief Stop on an invariant violation and print its source line.
 * @param ok Expected success condition.
 * @param line Source line of the failed assertion.
 */
void Check(bool ok, int line) {
    if (!ok) {
        std::fprintf(stderr, "Strata test failed at line %d, errno %d\n", line, errno);
        std::abort();
    }
}

#define STRATA_EXPECT(expr) Check((expr), __LINE__)

/**
 * @brief Test vault with no persistent secrets. Never use it for production storage.
 */
class TestVault final {
public:

    /**
     * @brief Install a unique secret without replacing an existing record.
     * @param id Opaque external key identifier.
     * @param key Secret bytes owned by the caller.
     * @return Zero on success or a positive errno.
     */
    int Create(const std::string& id, const Secret& key) noexcept {
        return keys_.emplace(id, key).second ? 0 : EEXIST;
    }

    /**
     * @brief Copy an existing secret from the trusted provider.
     * @param id Opaque external key identifier.
     * @param key Receives the requested secret without transferring vault ownership.
     * @return Zero on success or a positive errno.
     */
    int Load(const std::string& id, Secret& key) noexcept {
        if (!keys_.contains(id)) {
            return EACCES;
        }

        key = keys_.at(id);
        return 0;
    }

    /**
     * @brief Permanently retire the identified external secret.
     * @param id Opaque external key identifier.
     * @return Zero on success or a positive errno.
     */
    int Destroy(const std::string& id) noexcept {
        if (fail_after_ == 0) {
            fail_after_ = -1;
            return EIO;
        }
        if (fail_after_ > 0) {
            --fail_after_;
        }
        return keys_.erase(id) == 1 ? 0 : ENOENT;
    }

    /**
     * @brief Inspect remaining test keys after a failed or successful revocation.
     * @return Number of keys still in the fake provider.
     */
    std::size_t Count() const noexcept {
        return keys_.size();
    }

    /**
     * @brief Number of successful revocations before the next simulated I/O error.
     */
    int fail_after_ = -1;

private:

    /**
     * @brief Volatile test records indexed by key identifier.
     */
    std::map<std::string, Secret> keys_;
};

#if defined(STRATA_HAS_OPENSSL) && !defined(STRATA_NO_HISTORY)
/**
 * @brief Verify protected subtree preflight, partial key failure and crash-safe resumption.
 * @param file Isolated test volume.
 */
void DirectoryShredTest(const std::filesystem::path& file) {
    using Dev::Status;
    TestVault    provider;
    KeyStore     vault(&provider);
    std::int64_t id = 0;
    {
        Volume volume(&vault);
        STRATA_EXPECT(volume.Attach(file, TestOptions()) == 0 && volume.Mkdir("/tree") == 0);
        STRATA_EXPECT(volume.Mkdir("/tree/sub") == 0 && volume.Mkdir("/sibling") == 0);
        for (auto path : {"/tree/a", "/tree/sub/b"}) {
            STRATA_EXPECT(volume.CreateProtected(path) == 0);
            int fd = volume.Open(path, O_WRONLY);
            STRATA_EXPECT(fd >= 0 && volume.Write(fd, "test", 4) == 4 && volume.Close(fd) == 0);
        }
        STRATA_EXPECT(Dev::CreateVersion(volume, id) == Status::SUCCESS);

        /*
         * Reject the whole operation if even one entry cannot be erased safely.
         */
        int fd = volume.Open("/tree/plain", O_CREAT | O_RDWR);
        STRATA_EXPECT(fd >= 0 && volume.Close(fd) == 0);
        STRATA_EXPECT(Dev::ShredDirectory(volume, "/tree") == Status::UNSUPPORTED);
        STRATA_EXPECT(volume.Unlink("/tree/plain") == 0);
        fd = volume.Open("/tree/a", O_RDONLY);
        STRATA_EXPECT(fd >= 0 && Dev::ShredDirectory(volume, "/tree") == Status::BUSY);
        STRATA_EXPECT(volume.Close(fd) == 0 && volume.Rename("/tree/sub/b", "/outside") == 0);
        STRATA_EXPECT(Dev::ShredDirectory(volume, "/tree") == Status::BUSY);
        std::vector<unsigned char> bytes;
        STRATA_EXPECT(
            provider.Count() == 2 && volume.ReadFile("/outside", bytes) == 0 && bytes.size() == 4);
        STRATA_EXPECT(
            volume.Rename("/outside", "/tree/sub/b") == 0 && volume.Unlink("/tree/a") == 0);
        provider.fail_after_ = 1;
        STRATA_EXPECT(Dev::ShredDirectory(volume, "/tree") == Status::REVOCATION_PENDING);
        STRATA_EXPECT(provider.Count() == 1);
    }

    Volume volume(&vault);
    STRATA_EXPECT(volume.Attach(file, TestOptions()) == 0);
    STRATA_EXPECT(Dev::ResumeShred(volume, "/tree") == Status::SUCCESS && provider.Count() == 0);
    STRATA_EXPECT(Dev::ResumeShred(volume, "/tree") == Status::NOT_FOUND);
    Version info;
    STRATA_EXPECT(volume.StatVersion("/tree", id, info) < 0 && errno == ENOENT);
    STRATA_EXPECT(Dev::Rollback(volume, id) == Status::SUCCESS);
    STRATA_EXPECT(volume.Stat("/tree/sub/b", info) < 0 && errno == ENOENT);
    STRATA_EXPECT(volume.Stat("/tree/a", info) < 0 && errno == ENOENT);
    STRATA_EXPECT(volume.Stat("/sibling", info) == 0);
    STRATA_EXPECT(volume.Mkdir("/tree") == 0 && volume.CreateProtected("/tree/new") == 0);
    STRATA_EXPECT(Dev::ShredDirectory(volume, "/tree") == Status::SUCCESS && provider.Count() == 0);
}
#endif

/**
 * @brief Check redaction, open-file refusal and protected key destruction.
 * @param file Host path to the single volume container.
 */
void EraseTest(const std::filesystem::path& file) {
    /*
     * Keep all test secrets in memory and never touch the user's real Keychain.
     */
    TestVault provider;
    KeyStore  vault(&provider);

    /*
     * Own the exclusive test connection for this scope.
     */
    Volume volume(&vault);
    STRATA_EXPECT(volume.Attach(file, TestOptions()) == 0);

    /*
     * Keep the file open across the mutations under test.
     */
    int fd = volume.Open("/plain", O_CREAT | O_RDWR);
    STRATA_EXPECT(fd >= 0 && volume.Write(fd, "test", 4) == 4);
    STRATA_EXPECT(volume.Close(fd) == 0);
    STRATA_EXPECT(volume.Shred("/plain") == -1 && errno == ENOTSUP);
#ifndef STRATA_NO_HISTORY
    std::int64_t erased = 0;
    STRATA_EXPECT(volume.CreateSnapshot(erased) == 0);
#endif
    STRATA_EXPECT(volume.Purge("/plain") == 0);
    std::vector<Version> versions;

#ifndef STRATA_NO_HISTORY
    STRATA_EXPECT(volume.History("/plain", versions) < 0 && errno == ENOENT);
    Version missing;
    STRATA_EXPECT(volume.StatVersion("/plain", erased, missing) < 0 && errno == ENOENT);
#endif
#ifdef STRATA_HAS_OPENSSL
    STRATA_EXPECT(volume.CreateProtected("/private") == 0);
    fd = volume.Open("/private", O_RDWR);
    STRATA_EXPECT(fd >= 0 && volume.Write(fd, "my protected value", 18) == 18);
    STRATA_EXPECT(volume.Edit(fd, [](FileEdit& edit) {
        STRATA_EXPECT(edit.Pwrite("Y", 1, 1) == 1);
        char data[2]{};
        STRATA_EXPECT(edit.Pread(data, 2, 0) == 2 && data[1] == 'Y');
        return edit.Pwrite("y", 1, 1) == 1 ? 0 : -1;
    }) == 0);
#ifndef STRATA_NO_HISTORY
    STRATA_EXPECT(volume.CreateSnapshot(erased) == 0);
#endif
    STRATA_EXPECT(volume.Rename("/private", "/secret") == 0);
    STRATA_EXPECT(volume.Shred("/secret") < 0 && errno == EBUSY);
    STRATA_EXPECT(volume.Close(fd) == 0);
    std::vector<unsigned char> data;
    STRATA_EXPECT(
        volume.ReadFile("/secret", data) == 0 &&
        std::string(data.begin(), data.end()) == "my protected value");
    STRATA_EXPECT(volume.Shred("/secret") == 0);
    Version info;
    STRATA_EXPECT(volume.Stat("/secret", info) < 0 && errno == ENOENT);

#ifndef STRATA_NO_HISTORY
    STRATA_EXPECT(volume.History("/private", versions) < 0 && errno == ENOENT);
    STRATA_EXPECT(volume.StatVersion("/private", erased, missing) < 0 && errno == ENOENT);
#endif
#else
    STRATA_EXPECT(volume.CreateProtected("/private") < 0 && errno == ENOTSUP);
#endif
}

/**
 * @brief Check all-or-nothing mutation and cursor restoration.
 * @param file Host path to the single volume container.
 */
void BatchTest(const std::filesystem::path& file) {
    Volume volume;
    STRATA_EXPECT(volume.Attach(file, TestOptions()) == 0);

    /*
     * Keep the file open across the mutations under test.
     */
    int fd = volume.Open("/batched", O_CREAT | O_RDWR);
    STRATA_EXPECT(volume.Write(fd, "hello", 5) == 5);
    STRATA_EXPECT(volume.Batch([&](Volume& transaction) {
        STRATA_EXPECT(transaction.Mkdir("/failure") == 0);
        STRATA_EXPECT(transaction.Write(fd, "oops", 4) == 4);
        STRATA_EXPECT(transaction.Unlink("/missing") == -1);
        return 0;
    }) == -1 && errno == ENOENT);
    Version info;
    STRATA_EXPECT(volume.Stat("/failure", info) < 0 && errno == ENOENT);
    STRATA_EXPECT(volume.Lseek(fd, 0, SEEK_CUR) == 5);
    STRATA_EXPECT(volume.Fstat(fd, info) == 0 && info.size_ == 5);
    STRATA_EXPECT(volume.Batch([&](Volume& transaction) {
        STRATA_EXPECT(transaction.Mkdir("/success") == 0);
        return transaction.Write(fd, "!", 1) == 1 ? 0 : -1;
    }) == 0);
    STRATA_EXPECT(volume.Close(fd) == 0);
}

/**
 * @brief Verify page invalidation on write, sparse growth, failed batches and historic restore.
 * @param file Private test container with one page of cache space.
 */
void PageCacheTest(const std::filesystem::path& file) {
    Options options      = TestOptions();
    options.page_size_   = 512;
    options.block_size_  = 1024;
    options.cache_bytes_ = 512;
    Volume volume;
    STRATA_EXPECT(volume.Attach(file, options) == 0);
    auto fd = volume.Open("/page", O_CREAT | O_RDWR);
    STRATA_EXPECT(fd >= 0);
    STRATA_EXPECT(volume.Pwrite(fd, "abc", 3, 510) == 3);
    Version old;
    STRATA_EXPECT(volume.Fstat(fd, old) == 0);
#ifndef STRATA_NO_HISTORY
    STRATA_EXPECT(volume.CreateSnapshot(old.snapshot_) == 0);
#endif

    /*
     * Read a two-page boundary, then keep the first page resident across a speculative write.
     */
    char bytes[3]{};
    STRATA_EXPECT(volume.Pread(fd, bytes, 3, 510) == 3 && std::string(bytes, 3) == "abc");
    STRATA_EXPECT(volume.Pread(fd, bytes, 2, 510) == 2 && bytes[0] == 'a');
    STRATA_EXPECT(volume.Batch([&](Volume& batch) {
        STRATA_EXPECT(batch.Pwrite(fd, "x", 1, 510) == 1);
        STRATA_EXPECT(batch.Pread(fd, bytes, 2, 510) == 2 && bytes[0] == 'x');
        return -1;
    }) == -1 && errno == ECANCELED);
    STRATA_EXPECT(volume.Pread(fd, bytes, 2, 510) == 2 && bytes[0] == 'a');

    /*
     * Reusing a cache slot after trimming must not expose the old suffix or a moved name.
     */
    STRATA_EXPECT(volume.Pwrite(fd, "z", 1, 510) == 1);
    STRATA_EXPECT(volume.Pread(fd, bytes, 2, 510) == 2 && bytes[0] == 'z');
    STRATA_EXPECT(volume.Ftruncate(fd, 511) == 0 && volume.Ftruncate(fd, 513) == 0);
    STRATA_EXPECT(volume.Pread(fd, bytes, 3, 510) == 3);
    STRATA_EXPECT(bytes[0] == 'z' && bytes[1] == 0 && bytes[2] == 0);
    STRATA_EXPECT(volume.Close(fd) == 0);

#ifndef STRATA_NO_HISTORY
    STRATA_EXPECT(volume.Rollback(old.snapshot_) == 0);
    STRATA_EXPECT(volume.Rename("/page", "/renamed") == 0);
    fd = volume.Open("/renamed", O_RDONLY);
    STRATA_EXPECT(fd >= 0);
    STRATA_EXPECT(volume.Pread(fd, bytes, 3, 510) == 3 && std::string(bytes, 3) == "abc");
    STRATA_EXPECT(volume.Close(fd) == 0);
#endif
}

/**
 * @brief Check partial overwrites, sparse extension and truncation against a byte-vector model.
 * @param file Disposable container reopened after each operation group.
 * @param cacheBytes File cache budget, zero exercises the database-only read path.
 */
void MutationTest(const std::filesystem::path& file, std::int64_t cacheBytes) {
    /*
     * A segment has two leaves. Exact boundary sizes exercise both pruning levels.
     */
    Options options                     = TestOptions();
    options.page_size_                  = 512;
    options.block_size_                 = 16384;
    options.cache_bytes_                = cacheBytes;
    options.retention_                  = 8;
    constexpr std::size_t      kSizes[] = {0, 512, 513, 8192, 16384, 32769, 65536};
    std::mt19937               random(271828);
    std::vector<unsigned char> expected;
    std::vector<unsigned char> actual;

    for (unsigned pass = 0; pass < 9; ++pass) {
        Volume volume;
        STRATA_EXPECT(volume.Attach(file, options) == 0);
        auto fd = volume.Open("/mixed", O_CREAT | O_RDWR);
        STRATA_EXPECT(fd >= 0);
        STRATA_EXPECT(volume.ReadFile("/mixed", actual) == 0 && actual == expected);

        /*
         * Make all commits visible on the next reopen, including a short final write after
         * a truncation. A cache hit alone must never suffice to pass this test.
         */
        STRATA_EXPECT(volume.Batch([&](Volume& batch) {
            for (unsigned step = 0; step < 24; ++step) {
                if (step % 3 == 0) {
                    auto size = kSizes[(step / 3 + pass) % std::size(kSizes)];
                    STRATA_EXPECT(batch.Ftruncate(fd, size) == 0);
                    expected.resize(size);
                } else {
                    auto                       offset = random() % 60000;
                    std::vector<unsigned char> patch(1 + random() % 4096);
                    for (auto& byte : patch) {
                        byte = static_cast<unsigned char>(random());
                    }
                    STRATA_EXPECT(
                        batch.Pwrite(fd, patch.data(), patch.size(), offset) ==
                        static_cast<std::int64_t>(patch.size()));
                    expected.resize(std::max(expected.size(), offset + patch.size()));
                    std::copy(patch.begin(), patch.end(), expected.begin() + offset);
                }

                STRATA_EXPECT(batch.ReadFile("/mixed", actual) == 0 && actual == expected);
            }

            return 0;
        }) == 0);
        STRATA_EXPECT(volume.Close(fd) == 0);
    }

    Volume check;
    STRATA_EXPECT(check.Attach(file, TestOptions()) == 0);
    STRATA_EXPECT(check.ReadFile("/mixed", actual) == 0 && actual == expected);
}

/**
 * @brief Exercise stripe boundaries, sparse petabyte offsets and extent relocation.
 * @param file Host path to the single volume container.
 */
void LayoutTest(const std::filesystem::path& file) {
    Options options        = TestOptions();
    options.retention_     = 1;
    options.compression_   = 0;
    options.page_size_     = 65536;
    options.max_file_size_ = options.max_volume_size_ = 1LL << 51;
    options.cache_bytes_                              = 0;
    std::vector<unsigned char> bytes(9 * 1024 * 1024);

    /*
     * Generate reproducible input that is unlikely to share accidental page contents.
     */
    std::mt19937 rng(321);
    for (auto& byte : bytes) {
        byte = rng();
    }

    {
        Volume volume;
        STRATA_EXPECT(volume.Attach(file, options) == 0);

        /*
         * Keep the file open across the mutations under test.
         */
        auto fd = volume.Open("/first", O_CREAT | O_RDWR);
        STRATA_EXPECT(fd >= 0 && volume.Write(fd, bytes.data() + 1, 65536) == 65536);
        STRATA_EXPECT(volume.Close(fd) == 0);
        fd = volume.Open("/data", O_CREAT | O_RDWR);
        STRATA_EXPECT(
            volume.Write(fd, bytes.data(), bytes.size()) ==
            static_cast<std::int64_t>(bytes.size()));

        /*
         * Exercise 64-bit offsets without allocating a physical petabyte.
         */
        constexpr std::int64_t kPetabyte = 1LL << 50;
        STRATA_EXPECT(volume.Pwrite(fd, "END", 3, kPetabyte) == 3);
        char sample[4] = {};
        STRATA_EXPECT(
            volume.Pread(fd, sample, 4, kPetabyte - 1) == 4 &&
            std::string(sample, 4) == std::string("\0END", 4));
        STRATA_EXPECT(volume.Ftruncate(fd, bytes.size()) == 0);
        STRATA_EXPECT(volume.Close(fd) == 0);
        STRATA_EXPECT(volume.Unlink("/first") == 0);
        STRATA_EXPECT(volume.Compact() == 0);
    }

    {
        Volume volume;
        STRATA_EXPECT(volume.Attach(file, TestOptions()) == 0);
        std::vector<unsigned char> restored;
        STRATA_EXPECT(volume.ReadFile("/data", restored) == 0 && restored == bytes);
        STRATA_EXPECT(volume.Batch([&](Volume& batch) {
            for (int i = 0; i < 256; ++i) {
                STRATA_EXPECT(batch.Mkdir("/name-long-" + std::to_string(i)) == 0);
            }

            return 0;
        }) == 0);
    }
    Volume check;
    STRATA_EXPECT(check.Attach(file, TestOptions()) == 0);
    std::vector<std::string> names;
    STRATA_EXPECT(check.Readdir("/", names) == 0 && names.size() == 257);
    std::vector<unsigned char> restored;
    STRATA_EXPECT(check.ReadFile("/data", restored) == 0 && restored == bytes);
}
#if defined(STRATA_TEST_FORK)

/**
 * @brief Terminate a writer inside a transaction and recover the previous committed bytes.
 * @param file Host path to the single volume container.
 */
void CrashTest(const std::filesystem::path& file) {
    /*
     * The child terminates inside a batch without running C++ destructors.
     */
    auto pid = fork();
    STRATA_EXPECT(pid >= 0);

    if (pid == 0) {
        Volume volume;
        STRATA_EXPECT(volume.Attach(file, TestOptions()) == 0);

        /*
         * Keep the file open across the mutations under test.
         */
        auto fd = volume.Open("/survivor", O_CREAT | O_RDWR);
        STRATA_EXPECT(volume.Write(fd, "old", 3) == 3);
        int status = volume.Batch([&](Volume& transaction) -> int {
            STRATA_EXPECT(transaction.Pwrite(fd, "new", 3, 0) == 3);
            _exit(0);
        });
        _exit(status ? 2 : 1);
    }

    int status = 0;
    STRATA_EXPECT(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0);
    Volume volume;
    STRATA_EXPECT(volume.Attach(file, TestOptions()) == 0);
    std::vector<unsigned char> bytes;
    STRATA_EXPECT(
        volume.ReadFile("/survivor", bytes) == 0 &&
        std::string(bytes.begin(), bytes.end()) == "old");
}
#endif
#ifndef STRATA_NO_HISTORY

/**
 * @brief Validate eight-byte growth for eight versions, checkpoint replay and reclamation.
 * @param file Disposable container with compression and caching disabled.
 */
void DeltaTest(const std::filesystem::path& file) {
    /*
     * A nonzero suffix makes the uncompressed base exactly one page.
     */
    Options options      = TestOptions();
    options.compression_ = 0;
    options.cache_bytes_ = 0;
    std::vector<unsigned char> expected(65536, 99);
    std::vector<unsigned char> actual;
    std::vector<Version>       versions;
    {
        Volume volume;
        STRATA_EXPECT(volume.Attach(file, options) == 0);
        int fd = volume.Open("/page", O_CREAT | O_RDWR);
        STRATA_EXPECT(fd >= 0 && volume.Write(fd, expected.data(), expected.size()) == 65536);
        std::int64_t view = 0;
        STRATA_EXPECT(volume.CreateSnapshot(view) == 0);
        for (int i = 0; i < 26; ++i) {
            auto pos      = i * 23;
            expected[pos] = static_cast<unsigned char>(i);
            STRATA_EXPECT(volume.Pwrite(fd, &expected[pos], 1, pos) == 1);
            STRATA_EXPECT(volume.CreateSnapshot(view) == 0);
            if (i == 7) {
                Space space;
                STRATA_EXPECT(volume.Usage(space) == 0 && space.payload_ == 65536 + 8);
            }
            STRATA_EXPECT(volume.ReadFile("/page", actual) == 0 && actual == expected);
        }
        STRATA_EXPECT(volume.Close(fd) == 0);
    }

    /*
     * Every snapshot must remain independently readable. Pruning old snapshots
     * keeps any predecessor still reachable through the newest delta.
     */
    {
        Volume volume;
        STRATA_EXPECT(volume.Attach(file, TestOptions()) == 0);
        STRATA_EXPECT(volume.History("/page", versions) == 0 && versions.size() == 27);
        for (int i = 0; i <= 26; ++i) {
            const auto& version = versions[i];
            if (i < 26) {
                STRATA_EXPECT(version.parent_ == versions[i + 1].version_);
            }
            STRATA_EXPECT(
                volume.PreadVersion("/page", version.snapshot_, actual.data(), actual.size(), 0) ==
                65536);
            for (int j = 0; j < 26; ++j) {
                STRATA_EXPECT(actual[j * 23] == (j < 26 - i ? j : 99));
            }
        }
        STRATA_EXPECT(volume.SetRetention(1) == 0 && volume.Compact() == 0);
        STRATA_EXPECT(volume.ReadFile("/page", actual) == 0 && actual == expected);
    }
    Volume volume;
    STRATA_EXPECT(
        volume.Attach(file, TestOptions()) == 0 && volume.ReadFile("/page", actual) == 0 &&
        actual == expected);
    Space space;
    STRATA_EXPECT(volume.Usage(space) == 0 && space.payload_ == 65536 + 8);
    std::int64_t empty = 0;
    STRATA_EXPECT(volume.Unlink("/page") == 0 && volume.Usage(space) == 0 && space.payload_ > 0);
    STRATA_EXPECT(volume.CreateSnapshot(empty) == 0);
    STRATA_EXPECT(
        volume.StatVersion("/page", versions.front().snapshot_, versions.back()) < 0 &&
        errno == ENOENT);
    STRATA_EXPECT(volume.TriggerGc() == 0 && volume.WaitForGc() == 0 && volume.Usage(space) == 0);
    STRATA_EXPECT(space.payload_ == 0 && space.content_end_ == 0 && space.fragments_ == 0);
}

/**
 * @brief Exercise block sharing, rename, unlink, indexing and subtree restoration.
 * @param file Host path to the single volume container.
 */
void HistoryTest(const std::filesystem::path& file) {
    Volume  volume;
    Options options     = TestOptions();
    options.block_size_ = 4096;
    options.page_size_  = 1024;
    STRATA_EXPECT(volume.Attach(file, options) == 0);
    Volume other;
    STRATA_EXPECT(other.Attach(file, TestOptions()) == -1 && errno == EBUSY);
    STRATA_EXPECT(volume.Mkdir("/abc") == 0);
    STRATA_EXPECT(volume.Mkdir("/abc/dir") == 0);

    /*
     * Keep the file open across the mutations under test.
     */
    int fd = volume.Open("/abc/dir/中文Test.bin", O_CREAT | O_RDWR);
    STRATA_EXPECT(fd >= 3);
    STRATA_EXPECT(volume.Write(fd, "abc", 3) == 3);
    STRATA_EXPECT(volume.Pwrite(fd, "123456", 6, 4094) == 6);
    STRATA_EXPECT(volume.Lseek(fd, 0, SEEK_CUR) == 3);
    Version before;
    STRATA_EXPECT(volume.Stat("/abc", before) == 0);
    STRATA_EXPECT(volume.CreateSnapshot(before.snapshot_) == 0);
    std::vector<Block> blocks;
    STRATA_EXPECT(
        volume.Blocks("/abc/dir/中文Test.bin", before.snapshot_, blocks) == 0 &&
        blocks.size() == 2);
    STRATA_EXPECT(volume.Pwrite(fd, "!", 1, 1) == 1);
    Version now;
    STRATA_EXPECT(volume.Fstat(fd, now) == 0);
    STRATA_EXPECT(volume.CreateSnapshot(now.snapshot_) == 0);
    STRATA_EXPECT(volume.Blocks("/abc/dir/中文Test.bin", now.snapshot_, blocks) == 0);
    STRATA_EXPECT(blocks[0].version_ == now.version_ && blocks[1].version_ == before.version_);
    char buf[8] = {};
    STRATA_EXPECT(volume.Pread(fd, buf, 8, 4092) == 8 && std::string(buf + 2, 6) == "123456");
    STRATA_EXPECT(volume.Ftruncate(fd, 2) == 0);
    STRATA_EXPECT(volume.Ftruncate(fd, 8192) == 0);
    STRATA_EXPECT(volume.Pread(fd, buf, 8, 0) == 8 && buf[1] == '!' && buf[2] == 0);
    STRATA_EXPECT(volume.Pread(fd, buf, 8, 4092) == 8 && buf[4] == 0);
    STRATA_EXPECT(volume.Rename("/abc/dir", "/abc/moved") == 0);
    STRATA_EXPECT(volume.Write(fd, "X", 1) == 1);
    STRATA_EXPECT(volume.Unlink("/abc/moved/中文Test.bin") == 0);
    STRATA_EXPECT(volume.Pread(fd, buf, 4, 0) == 4 && buf[3] == 'X');
    STRATA_EXPECT(volume.Close(fd) == 0);
    STRATA_EXPECT(volume.Mkdir("/untouched") == 0);
    STRATA_EXPECT(volume.Rollback(before.snapshot_) == 0);
    STRATA_EXPECT(volume.Stat("/untouched", now) < 0 && errno == ENOENT);
    STRATA_EXPECT(volume.Stat("/abc/moved", now) < 0 && errno == ENOENT);
    std::vector<std::string> matches;

#ifdef STRATA_NO_SEARCH
    STRATA_EXPECT(volume.Search("/", "test", matches) < 0 && errno == ENOTSUP);
#else
    STRATA_EXPECT(volume.Search("/", "中文tE", matches) == 0 && matches.size() == 1);
    STRATA_EXPECT(volume.Search("/abc", "TEST.bin", matches) == 0 && matches.size() == 1);
    STRATA_EXPECT(volume.Search("/untouched", "Test", matches) < 0 && errno == ENOENT);
#endif

    std::vector<unsigned char> data;
    STRATA_EXPECT(
        volume.ReadFile("/abc/dir/中文Test.bin", data) == 0 && data.size() == 4100 &&
        data.back() == '6');
    STRATA_EXPECT(volume.Truncate("/abc/dir/中文Test.bin", 0) == 0);
    STRATA_EXPECT(volume.ReadFile("/abc/dir/中文Test.bin", data) == 0 && data.empty());
    STRATA_EXPECT(volume.Rollback(before.snapshot_) == 0);
    STRATA_EXPECT(volume.ReadFile("/abc/dir/中文Test.bin", data) == 0 && data.size() == 4100);
    STRATA_EXPECT(volume.Rmdir("/abc") < 0 && errno == ENOTEMPTY);
    STRATA_EXPECT(volume.Rename("/abc", "/abc/loop") < 0 && errno == EINVAL);

    if (!Platform::Capabilities().directory_) {
        Platform::MountSession session(volume, "/absent");
        STRATA_EXPECT(session.Mount() == Dev::Status::UNSUPPORTED && errno == ENOTSUP);
    }
}

/**
 * @brief Check persisted geometry and bounded retention after reopening.
 * @param file Host path to the single volume container.
 */
void RetentionTest(const std::filesystem::path& file) {
    Volume  volume;
    Options options = TestOptions();
    STRATA_EXPECT(volume.Attach(file, TestOptions()) == 0);
    STRATA_EXPECT(
        volume.Settings(options) == 0 && options.page_size_ == 1024 &&
        options.block_size_ == 4096 && options.retention_ == 64);

    /*
     * Keep the file open across the mutations under test.
     */
    int          fd   = volume.Open("/a", O_RDWR | O_CREAT);
    std::int64_t view = 0;
    for (int i = 1; i <= 70; i++) {
        STRATA_EXPECT(volume.Write(fd, &i, sizeof(i)) == sizeof(i));
        STRATA_EXPECT(volume.CreateSnapshot(view) == 0);
    }
    std::vector<Version> history;
    STRATA_EXPECT(volume.History("/a", history) == 0 && history.size() == 64);
    STRATA_EXPECT(volume.SetRetention(1) == 0);
    STRATA_EXPECT(volume.History("/a", history) == 0 && history.size() == 1);
    STRATA_EXPECT(volume.Pwrite(fd, "X", 1, 6) == 1);
    int n = 0;
    STRATA_EXPECT(volume.Pread(fd, &n, sizeof(n), 0) == sizeof(n) && n == 1);
    STRATA_EXPECT(volume.Fsync(fd) == 0 && volume.Close(fd) == 0);
    STRATA_EXPECT(volume.Read(fd, &n, 1) == -1 && errno == EBADF);
    STRATA_EXPECT(volume.Compact() == 0);
}
#endif

/**
 * @brief Force an out-of-space rollback and verify subsequent growth and trimming.
 * @param file Host path to the single volume container.
 */
void CapacityTest(const std::filesystem::path& file) {
    Volume  volume;
    Options options        = TestOptions();
    options.retention_     = 1;
    options.workspace_     = false;
    options.reclaim_pages_ = 0;
    STRATA_EXPECT(volume.Attach(file, options) == 0);

    /*
     * Keep the file open across the mutations under test.
     */
    int                        fd = volume.Open("/x", O_RDWR | O_CREAT);
    std::vector<unsigned char> bytes(1024 * 1024, 'A');
    STRATA_EXPECT(volume.Write(fd, bytes.data(), bytes.size()) == 1024 * 1024);
    Space space;
    STRATA_EXPECT(volume.Usage(space) == 0);

#ifndef STRATA_NO_DEDUPLICATION
    STRATA_EXPECT(space.raw_ == 65536);
#endif
#ifndef STRATA_NO_COMPRESSION
    STRATA_EXPECT(space.payload_ < space.raw_);
#endif

    STRATA_EXPECT(volume.SetCapacity(space.volume_ + 65536) == 0);
    std::mt19937 random(1234);
    for (auto& byte : bytes) {
        byte = random();
    }

    STRATA_EXPECT(volume.Pwrite(fd, bytes.data(), bytes.size(), 0) < 0 && errno == ENOSPC);
    STRATA_EXPECT(volume.Edit(fd, [&](FileEdit& edit) {
        return edit.Pwrite(bytes.data(), bytes.size(), 0) == static_cast<std::int64_t>(bytes.size())
                   ? 0
                   : -1;
    }) < 0 && errno == ENOSPC);
    char first = 0;
    STRATA_EXPECT(volume.Pread(fd, &first, 1, 0) == 1 && first == 'A');
    STRATA_EXPECT(volume.SetCapacity(0) == 0);
    STRATA_EXPECT(volume.Pwrite(fd, bytes.data(), bytes.size(), 0) == 1024 * 1024);
    STRATA_EXPECT(volume.Close(fd) == 0);

    /*
     * Measure the physical effect of deleting the last retained reference.
     */
    auto peak = std::filesystem::file_size(file);
    STRATA_EXPECT(volume.Unlink("/x") == 0);
    STRATA_EXPECT(volume.Usage(space) == 0 && space.reusable_ > 500000 && space.payload_ == 0);
    STRATA_EXPECT(volume.Reclaim() == 0 && std::filesystem::file_size(file) < peak / 2);
}

/**
 * @brief Verify directory-relative access, descriptor aliases, rename and permission masking.
 * @param file Private volume path.
 */
void SessionTest(const std::filesystem::path& file) {
    Volume volume;
    STRATA_EXPECT(volume.Attach(file, TestOptions()) == 0);
    Posix session(volume);
    STRATA_EXPECT(session.MkdirAt(kWorkingDirectory, "/folder") == 0);
    int dir = session.Open("/folder", O_RDONLY);
    STRATA_EXPECT(dir >= 0 && session.Chdir("/folder") == 0);
    STRATA_EXPECT(session.Umask(0077) == 0022);
    int     fd = session.OpenAt(dir, "item", O_CREAT | O_RDWR, 0666);
    Version info;
    STRATA_EXPECT(fd >= 0 && session.Fstat(fd, info) == 0 && (info.mode_ & 0777) == 0600);
    STRATA_EXPECT(session.Write(fd, "abc", 3) == 3);
    int  alias = session.Dup(fd);
    char byte  = 0;
    STRATA_EXPECT(alias >= 0 && session.Lseek(alias, 0, SEEK_SET) == 0);
    STRATA_EXPECT(session.Read(fd, &byte, 1) == 1 && byte == 'a');
    STRATA_EXPECT(session.Read(alias, &byte, 1) == 1 && byte == 'b');
    STRATA_EXPECT(session.Dup2(alias, 31) == 31 && session.Close(fd) == 0);
    STRATA_EXPECT(session.RenameAt(dir, "../folder", dir, "../moved") == 0);
    std::string path;
    STRATA_EXPECT(session.Getcwd(path) == 0 && path == "/moved");
    STRATA_EXPECT(session.Open("item/../bad", O_CREAT | O_WRONLY) < 0 && errno == ENOTDIR);
    STRATA_EXPECT(session.Chmod("item", 0644) == 0);
    STRATA_EXPECT(session.FstatAt(dir, "item", info) == 0 && (info.mode_ & 0777) == 0644);
    STRATA_EXPECT(session.UnlinkAt(dir, "item", false) == 0);
    STRATA_EXPECT(session.Read(31, &byte, 1) == 1 && byte == 'c');
    STRATA_EXPECT(session.Close(alias) == 0 && session.Close(31) == 0);
    STRATA_EXPECT(session.Chdir("../../..") == 0 && session.Getcwd(path) == 0 && path == "/");
    STRATA_EXPECT(
        session.Close(dir) == 0 && session.UnlinkAt(kWorkingDirectory, "moved", true) == 0);
}

/**
 * @brief Check logical capacity, file count and failed transaction recovery after reopen.
 * @param file Private volume path.
 */
void LimitsTest(const std::filesystem::path& file) {
    Options options          = TestOptions();
    options.max_volume_size_ = 9;
    options.max_files_       = 2;
    options.max_file_size_   = 6;
    {
        Volume volume;
        STRATA_EXPECT(volume.Attach(file, options) == 0);
        int a = volume.Open("/a", O_CREAT | O_WRONLY);
        int b = volume.Open("/b", O_CREAT | O_WRONLY);
        STRATA_EXPECT(a >= 0 && b >= 0);
        STRATA_EXPECT(volume.Ftruncate(a, 7) < 0 && errno == EFBIG);
        STRATA_EXPECT(volume.Ftruncate(a, 6) == 0);
        STRATA_EXPECT(volume.Ftruncate(b, 4) < 0 && errno == ENOSPC);
        STRATA_EXPECT(volume.Ftruncate(b, 3) == 0);
        STRATA_EXPECT(volume.Mkdir("/folder") == 0);
        STRATA_EXPECT(volume.Open("/c", O_CREAT | O_WRONLY) < 0 && errno == ENOSPC);
        STRATA_EXPECT(volume.Rename("/a", "/folder/a") == 0);
    }
    Volume volume;
    STRATA_EXPECT(volume.Attach(file, TestOptions()) == 0);
    STRATA_EXPECT(volume.Truncate("/b", 4) < 0 && errno == ENOSPC);
    STRATA_EXPECT(volume.Unlink("/folder/a") == 0 && volume.Truncate("/b", 6) == 0);
    int c = volume.Open("/c", O_CREAT | O_RDWR);
    STRATA_EXPECT(c >= 0 && volume.Close(c) == 0);
}
#ifndef STRATA_NO_HISTORY
/**
 * @brief Validate history, block sharing and rollback using only the volume file.
 * @param file Private volume path.
 */
void SnapshotTest(const std::filesystem::path& file) {
    Options options      = TestOptions();
    options.page_size_   = 512;
    options.block_size_  = 1024;
    options.cache_bytes_ = 0;
    Version past, latest;
    {
        Volume volume;
        STRATA_EXPECT(volume.Attach(file, options) == 0 && volume.Mkdir("/dir") == 0);
        int fd = volume.Open("/dir/file", O_CREAT | O_RDWR);
        STRATA_EXPECT(
            fd >= 0 && volume.Pwrite(fd, "abc", 3, 1023) == 3 && volume.Fstat(fd, past) == 0);
        STRATA_EXPECT(volume.CreateSnapshot(past.snapshot_, "baseline") == 0);
        STRATA_EXPECT(volume.Close(fd) == 0);
    }

    /*
     * A clean close leaves no external attribute store. An old directory alongside
     * a volume must stay untouched during writes, reopens and subtree rollbacks.
     */
    const std::filesystem::path legacy = file.string() + ".nodes";
    STRATA_EXPECT(!std::filesystem::exists(legacy));
    STRATA_EXPECT(std::filesystem::create_directory(legacy));
    STRATA_EXPECT(std::filesystem::create_directory(legacy / "preserve"));
    {
        Volume volume;
        STRATA_EXPECT(volume.Attach(file, TestOptions()) == 0);
        int fd = volume.Open("/dir/file", O_RDWR);
        STRATA_EXPECT(
            fd >= 0 && volume.Pwrite(fd, "z", 1, 1023) == 1 && volume.Fstat(fd, latest) == 0);
        STRATA_EXPECT(volume.CreateSnapshot(latest.snapshot_, "changed") == 0);
        STRATA_EXPECT(volume.Close(fd) == 0);
    }

    /*
     * Resolve both versions from the same B-tree after discarding all caches.
     */
    Volume volume;
    STRATA_EXPECT(volume.Attach(file, TestOptions()) == 0);
    Version info;
    STRATA_EXPECT(volume.Stat("/dir/file", info) == 0 && info.version_ == latest.version_);
    char bytes[3]{};
    STRATA_EXPECT(volume.PreadVersion("/dir/file", past.snapshot_, bytes, 3, 1023) == 3);
    STRATA_EXPECT(std::string_view(bytes, 3) == "abc");
    STRATA_EXPECT(volume.PreadVersion("/dir/file", latest.snapshot_, bytes, 3, 1023) == 3);
    STRATA_EXPECT(std::string_view(bytes, 3) == "zbc");
    std::vector<Block> versions;
    STRATA_EXPECT(volume.BlockHistory("/dir/file", 1, versions) == 0 && versions.size() == 2);
    STRATA_EXPECT(
        versions[0].version_ == versions[1].version_ &&
        versions[0].file_version_ == latest.snapshot_);
    STRATA_EXPECT(volume.BlockHistory("/dir/file", 0, versions) == 0 && versions.size() == 2);
    STRATA_EXPECT(versions[0].version_ != versions[1].version_);
    std::vector<std::string> entries;
    STRATA_EXPECT(volume.Mkdir("/dir/later") == 0);
    STRATA_EXPECT(
        volume.ReaddirVersion("/dir", past.snapshot_, entries) == 0 && entries.size() == 1 &&
        entries[0] == "file");
    STRATA_EXPECT(volume.Rollback(past.snapshot_) == 0 && volume.Rollback(latest.snapshot_) == 0);
    STRATA_EXPECT(volume.StatVersion("/dir/file", past.snapshot_, info) == 0 && info.size_ == 1026);
    STRATA_EXPECT(volume.Stat("/dir/later", info) < 0 && errno == ENOENT);
    STRATA_EXPECT(std::filesystem::is_directory(legacy / "preserve"));
    STRATA_EXPECT(
        std::distance(
            std::filesystem::directory_iterator(legacy), std::filesystem::directory_iterator()) ==
        1);
}
#endif

/**
 * @brief Check ordered overlapping writes, transaction abort, sparse spill and revision replay.
 * @param file Disposable volume path.
 * @param cache Whole-file image budget in bytes.
 * @param budget Sparse run budget in bytes.
 */
void EditTest(const std::filesystem::path& file, std::int64_t cache, std::int64_t budget) {
    /*
     * Tiny limits force spills and a transition from an image to a sparse mapping.
     */
    Options options      = TestOptions();
    options.page_size_   = 512;
    options.block_size_  = 1536;
    options.cache_bytes_ = cache;
    options.edit_bytes_  = budget;
    options.flush_bytes_ = 1301;
    std::vector<unsigned char> expected(820, 'a');
    std::vector<unsigned char> actual;
    Version                    first, second;
    {
        Volume volume;
        STRATA_EXPECT(volume.Attach(file, options) == 0);
        int fd = volume.Open("/file", O_CREAT | O_RDWR);
        STRATA_EXPECT(fd >= 0 && volume.Write(fd, expected.data(), expected.size()) == 820);
        STRATA_EXPECT(volume.Fstat(fd, first) == 0);
#ifndef STRATA_NO_HISTORY
        STRATA_EXPECT(volume.CreateSnapshot(first.snapshot_) == 0);
#endif
        STRATA_EXPECT(volume.Edit(fd, [&](FileEdit& edit) {
            /*
             * Cross page and block boundaries, overwrite a prefix and leave explicit zeros.
             */
            std::mt19937 random(21);
            for (int i = 0; i < 120; ++i) {
                std::size_t                pos = i == 0 ? 507 : random() % 8192;
                std::vector<unsigned char> patch(i == 0 ? 10 : 1 + random() % 1200);
                for (auto& byte : patch) {
                    byte = static_cast<unsigned char>(random());
                }
                patch.back() = 0;
                STRATA_EXPECT(
                    edit.Pwrite(patch.data(), patch.size(), pos) ==
                    static_cast<std::int64_t>(patch.size()));
                expected.resize(std::max(expected.size(), pos + patch.size()));
                std::copy(patch.begin(), patch.end(), expected.begin() + pos);
                if (i % 17 == 0) {
                    actual.resize(expected.size());
                    STRATA_EXPECT(
                        edit.Pread(actual.data(), actual.size(), 0) ==
                            static_cast<std::int64_t>(expected.size()) &&
                        actual == expected);
                }
            }
            return 0;
        }) == 0);
        STRATA_EXPECT(volume.Fstat(fd, second) == 0 && second.parent_ == first.version_);
#ifndef STRATA_NO_HISTORY
        STRATA_EXPECT(volume.CreateSnapshot(second.snapshot_) == 0);
#endif
        STRATA_EXPECT(volume.Lseek(fd, 0, SEEK_CUR) == 820);
        STRATA_EXPECT(volume.Edit(fd, [](FileEdit& edit) {
            return edit.Pwrite(nullptr, 0, 0) == 0 ? 0 : -1;
        }) == 0);
        Version same;
        STRATA_EXPECT(volume.Fstat(fd, same) == 0 && same.version_ == second.version_);

        /*
         * Ignored errors must poison the transaction, including reentrant descriptor changes.
         */
        STRATA_EXPECT(volume.Edit(fd, [&](FileEdit& edit) {
            STRATA_EXPECT(edit.Pwrite("bad", 3, 1) == 3 && volume.Close(fd) < 0 && errno == EBUSY);
            return 0;
        }) < 0 && errno == EBUSY);
        STRATA_EXPECT(volume.Edit(fd, [](FileEdit& edit) {
            STRATA_EXPECT(edit.Pwrite("bad", 3, -1) < 0 && errno == EINVAL);
            return 0;
        }) < 0 && errno == EINVAL);
        STRATA_EXPECT(volume.Batch([&](Volume& batch) {
            STRATA_EXPECT(batch.Edit(fd, [](FileEdit& edit) {
                return edit.Pwrite("bad", 3, 3) == 3 ? 0 : -1;
            }) == 0);
            return -1;
        }) < 0 && errno == ECANCELED);
        STRATA_EXPECT(volume.ReadFile("/file", actual) == 0 && actual == expected);
        STRATA_EXPECT(volume.Close(fd) == 0);
        fd = volume.Open("/file", O_RDONLY);
        STRATA_EXPECT(
            fd >= 0 && volume.Edit(fd, [](FileEdit&) { return 0; }) < 0 && errno == EBADF);
        STRATA_EXPECT(volume.Close(fd) == 0);
    }
    STRATA_EXPECT(!std::filesystem::exists(file.string() + ".nodes"));

    /*
     * Only the closed container travels to the second location.
     */
    auto copy = file.string() + ".copy";
    STRATA_EXPECT(std::filesystem::copy_file(file, copy));
    Volume volume;
    STRATA_EXPECT(volume.Attach(copy, options) == 0);
    STRATA_EXPECT(volume.ReadFile("/file", actual) == 0 && actual == expected);
#ifndef STRATA_NO_HISTORY
    std::vector<Version> versions;
    STRATA_EXPECT(
        volume.History("/file", versions) == 0 && versions.size() == 2 &&
        versions[0].parent_ == first.version_);
    STRATA_EXPECT(volume.Rollback(first.snapshot_) == 0);
    Version restored;
    STRATA_EXPECT(
        volume.Stat("/file", restored) == 0 && restored.source_ == first.version_ &&
        restored.parent_ == second.version_);
    STRATA_EXPECT(
        volume.ReadFile("/file", actual) == 0 && actual == std::vector<unsigned char>(820, 'a'));
    STRATA_EXPECT(volume.Rollback(second.snapshot_) == 0);
    STRATA_EXPECT(
        volume.Compact() == 0 && volume.ReadFile("/file", actual) == 0 && actual == expected);
#endif
}

/**
 * @brief Verify exact tail packing, best-fit splitting, coalescing and tail release.
 * @param file Private container.
 */
void TailTest(const std::filesystem::path& file) {
    /*
     * Even with 16 MiB logical segments, uncompressed payloads occupy only their actual bytes.
     */
    Options options      = TestOptions();
    options.retention_   = 1;
    options.compression_ = 0;
    Volume volume;
    STRATA_EXPECT(volume.Attach(file, options) == 0);
    auto create = [&](const char* name, int size) {
        std::vector<unsigned char> data(size, static_cast<unsigned char>(size));
        auto                       fd = volume.Open(name, O_CREAT | O_RDWR);
        STRATA_EXPECT(
            fd >= 0 && volume.Write(fd, data.data(), size) == size && volume.Close(fd) == 0);
    };
    create("/a", 83);
    create("/b", 131);
    create("/c", 73);
    Space space;
    STRATA_EXPECT(volume.Usage(space) == 0 && space.content_end_ == 287 && space.payload_ == 287);
    STRATA_EXPECT(volume.Unlink("/b") == 0);
    create("/d", 117);
    STRATA_EXPECT(
        volume.Usage(space) == 0 && space.holes_ == 14 && space.largest_hole_ == 14 &&
        space.fragments_ == 1);
    create("/e", 14);
    STRATA_EXPECT(volume.Usage(space) == 0 && space.holes_ == 0 && space.content_end_ == 287);
    STRATA_EXPECT(volume.Unlink("/d") == 0 && volume.Unlink("/e") == 0);
    STRATA_EXPECT(volume.Usage(space) == 0 && space.fragments_ == 1 && space.largest_hole_ == 131);
    STRATA_EXPECT(volume.Unlink("/c") == 0);
    STRATA_EXPECT(volume.Usage(space) == 0 && space.holes_ == 0 && space.content_end_ == 83);
}

/**
 * @brief Verify no automatic sync, explicit sync, rollback and per-open durable defaults.
 * @param file Disposable host path.
 */
void WorkspaceTest(const std::filesystem::path& file) {
    Version before;
    Version after;
    {
        Volume  volume;
        Options options = TestOptions();
        STRATA_EXPECT(options.cache_bytes_ == 128LL * 1024 * 1024 && !options.unsafe_no_sync_);
        options.workspace_      = false;
        options.unsafe_no_sync_ = true;
        STRATA_EXPECT(volume.Attach(file, options) < 0 && errno == EINVAL);
        options.workspace_ = true;
#ifndef STRATA_UNSAFE_BENCH
        STRATA_EXPECT(volume.Attach(file, options) < 0 && errno == ENOTSUP);
        options.unsafe_no_sync_ = false;
#endif
        STRATA_EXPECT(volume.Attach(file, options) == 0);
        STRATA_EXPECT(
            volume.Settings(options) == 0 && options.writeback_bytes_ == 128LL * 1024 * 1024);
        auto fd = volume.Open("/work", O_RDWR | O_CREAT);
        STRATA_EXPECT(fd >= 0 && volume.Flush() == 0);

        /*
         * Count actual container sync requests around the complete transaction.
         */
#ifndef STRATA_NO_PERF
        Detail::Profile profile;
        Detail::current_profile = &profile;
#endif
        STRATA_EXPECT(volume.Pwrite(fd, "start", 5, 0) == 5 && volume.Fstat(fd, before) == 0);
#ifndef STRATA_NO_HISTORY
        STRATA_EXPECT(volume.CreateSnapshot(before.snapshot_) == 0);
#endif
        STRATA_EXPECT(volume.Edit(fd, [](FileEdit& edit) {
            return edit.Pwrite("c", 1, 0) == 1 && edit.Pwrite("h", 1, 1) == 1 ? 0 : -1;
        }) == 0);
        STRATA_EXPECT(volume.Fstat(fd, after) == 0 && after.parent_ == before.version_);
        STRATA_EXPECT(volume.Batch([&](Volume& batch) {
            STRATA_EXPECT(batch.Pwrite(fd, "lost", 4, 0) == 4);
            return -1;
        }) < 0 && errno == ECANCELED);
#ifndef STRATA_NO_PERF
#ifdef STRATA_NO_HISTORY
        STRATA_EXPECT(profile.commits_ == 2);
#else
        STRATA_EXPECT(profile.commits_ == 3);
#endif
        const auto syncs = profile.syncs_;
        STRATA_EXPECT(options.unsafe_no_sync_ ? !syncs : syncs >= profile.commits_);
#endif
        STRATA_EXPECT(volume.Fsync(fd) == 0);
#ifndef STRATA_NO_PERF
        STRATA_EXPECT(profile.syncs_ == syncs + 1);
        Detail::current_profile = nullptr;
#endif
        STRATA_EXPECT(volume.Close(fd) == 0);
    }
    {
        /*
         * The unsafe benchmark flag never propagates to a subsequent default open.
         */
        Volume  volume;
        Options options = TestOptions();
        STRATA_EXPECT(
            volume.Attach(file, TestOptions()) == 0 && volume.Settings(options) == 0 &&
            options.workspace_ && options.writeback_bytes_ == Options::default_cache_bytes_ &&
            !options.unsafe_no_sync_);
        std::vector<unsigned char> actual;
        STRATA_EXPECT(
            volume.ReadFile("/work", actual) == 0 &&
            std::string(actual.begin(), actual.end()) == "chart");
#ifndef STRATA_NO_HISTORY
        char original[5]{};
        STRATA_EXPECT(
            volume.PreadVersion("/work", before.snapshot_, original, 5, 0) == 5 &&
            std::string_view(original, 5) == "start");
#endif
#ifndef STRATA_NO_PERF
        Detail::Profile profile;
        Detail::current_profile = &profile;
        STRATA_EXPECT(volume.Mkdir("/durable") == 0 && profile.commits_ == 0);
        STRATA_EXPECT(volume.Flush() == 0);
        Detail::current_profile = nullptr;
        STRATA_EXPECT(profile.commits_ == 1 && profile.syncs_ > 0);
#endif
    }
    Options options    = TestOptions();
    options.workspace_ = true;
    Volume  reopened;
    Version current;
    STRATA_EXPECT(
        reopened.Attach(file, options) == 0 && reopened.Stat("/work", current) == 0 &&
        current.version_ == after.version_);
}

/**
 * @brief Ensure concurrent cached lookups never observe a cancelled transaction.
 * @param file Private volume path.
 */
void IsolationTest(const std::filesystem::path& file) {
    Volume volume;
    STRATA_EXPECT(volume.Attach(file, TestOptions()) == 0 && volume.Mkdir("/before") == 0);
    Version info;
    STRATA_EXPECT(volume.Stat("/before", info) == 0);
    std::atomic<bool> ready = false;
    std::thread       reader([&] {
        ready.wait(false);
        Version current;
        STRATA_EXPECT(volume.Stat("/before", current) == 0 && current.version_ == info.version_);
        STRATA_EXPECT(volume.Stat("/after", current) < 0 && errno == ENOENT);
    });
    STRATA_EXPECT(volume.Batch([&](Volume& batch) {
        STRATA_EXPECT(batch.Rename("/before", "/after") == 0);
        ready.store(true);
        ready.notify_one();
        return -1;
    }) < 0 && errno == ECANCELED);
    reader.join();
}

/**
 * @brief Exercise deferred writes against a reference image and force observation barriers.
 * @param file Private test container.
 * @param cache Whole-file cache budget, zero to exercise the sparse run.
 */
void WriteBufferTest(const std::filesystem::path& file, std::int64_t cache) {
    /*
     * Reject out-of-range limits before creating a file. Small run budgets exercise
     * both automatic merging and an overwrite crossing the logical page boundary.
     */
    Options options          = TestOptions();
    options.cache_bytes_     = cache;
    options.compression_     = 0;
    options.writeback_bytes_ = -1;
    std::vector<unsigned char> model(131072, 27), result;
    {
        Volume volume;
        STRATA_EXPECT(volume.Attach(file, options) < 0 && errno == EINVAL);
        options.workspace_       = true;
        options.writeback_bytes_ = (1LL << 30) + 1;
        STRATA_EXPECT(volume.Attach(file, options) < 0 && errno == EINVAL);
        options.writeback_bytes_ = 16384;
        STRATA_EXPECT(volume.Attach(file, options) == 0);
        STRATA_EXPECT(volume.Settings(options) == 0 && options.writeback_bytes_ == 16384);
        int fd    = volume.Open("/run", O_CREAT | O_RDWR);
        int other = volume.Open("/run", O_RDONLY);
        STRATA_EXPECT(fd >= 0 && other >= 0);
        STRATA_EXPECT(volume.Write(fd, model.data(), model.size()) == 131072);
        STRATA_EXPECT(volume.Pwrite(other, "x", 1, 0) < 0 && errno == EBADF);
        STRATA_EXPECT(volume.Pwrite(fd, nullptr, 1, 1) < 0 && errno == EFAULT);
        STRATA_EXPECT(volume.Pwrite(fd, "x", 1, -1) < 0 && errno == EINVAL);

        /*
         * Ordered overlaps, distant cells, cross-page writes and partial runs.
         */
        std::mt19937 rng(641);
        for (int i = 0; i < 420; ++i) {
            const std::size_t size = i % 3 == 0 ? 4096 : 1 + rng() % 320;
            std::size_t       pos  = i % 11 == 0 ? 65535 : rng() % (model.size() - size + 1);
            std::vector<unsigned char> bytes(size, static_cast<unsigned char>(i));
            STRATA_EXPECT(
                volume.Pwrite(fd, bytes.data(), size, pos) == static_cast<std::int64_t>(size));
            std::copy(bytes.begin(), bytes.end(), model.begin() + pos);
            if (i % 53 == 0) {
                STRATA_EXPECT(volume.ReadFile("/run", result) == 0 && result == model);
            }
        }
        STRATA_EXPECT(volume.Flush() == 0);
        STRATA_EXPECT(volume.ReadFile("/run", result) == 0 && result == model);
        STRATA_EXPECT(volume.Pwrite(fd, "a", 1, 9) == 1);
        model[9]   = 'a';
        char value = 0;
        STRATA_EXPECT(volume.Pread(other, &value, 1, 9) == 1 && value == 'a');

#ifndef STRATA_NO_HISTORY
        /*
         * Snapshot an unflushed overwrite. Repeated edits without a snapshot do
         * not create public historical states. The same path may span several views.
         */
        std::int64_t saved = 0, next = 0;
        STRATA_EXPECT(volume.Pwrite(fd, "b", 1, 9) == 1);
        STRATA_EXPECT(volume.CreateSnapshot(saved, "first") == 0);
        STRATA_EXPECT(
            volume.CreateSnapshot(next, "unchanged") < 0 && errno == EALREADY && next == 0);
        STRATA_EXPECT(volume.Mkdir("/another") == 0);
        STRATA_EXPECT(volume.CreateSnapshot(next, "other path") == 0);
        for (int i = 0; i < 100; ++i) {
            STRATA_EXPECT(volume.Pwrite(fd, "c", 1, 9) == 1 && volume.Flush() == 0);
        }
        std::vector<Version> history;
        STRATA_EXPECT(volume.History("/run", history) == 0 && history.size() == 2);
        STRATA_EXPECT(history[0].snapshot_ == next && history[1].snapshot_ == saved);
        STRATA_EXPECT(history[0].version_ == history[1].version_);
        STRATA_EXPECT(volume.PreadVersion("/run", saved, &value, 1, 9) == 1 && value == 'b');
        STRATA_EXPECT(volume.Rollback(history[0].version_) < 0 && errno == ENOENT);
        STRATA_EXPECT(volume.SetRetention(1) == 0);
        STRATA_EXPECT(volume.Rollback(saved) < 0 && errno == ENOENT);
        STRATA_EXPECT(volume.Rollback(next) == 0);
        STRATA_EXPECT(volume.Pread(other, &value, 1, 9) == 1 && value == 'c');
        STRATA_EXPECT(volume.Close(fd) == 0);
        fd = volume.Open("/run", O_RDWR);
        STRATA_EXPECT(fd >= 0 && volume.Pread(fd, &value, 1, 9) == 1 && value == 'b');
        model[9] = 'b';
#endif
        STRATA_EXPECT(volume.Pwrite(fd, "x", 1, 11) == 1 && volume.Fsync(fd) == 0);
        model[11] = 'x';
        STRATA_EXPECT(volume.Pwrite(fd, "z", 1, 17) == 1 && volume.Close(fd) == 0);
        model[17] = 'z';
        STRATA_EXPECT(volume.Close(other) == 0);
    }

    /*
     * A different connection has no access to the old write buffer or image.
     */
    Volume reopened;
    STRATA_EXPECT(reopened.Attach(file, TestOptions()) == 0);
    STRATA_EXPECT(reopened.ReadFile("/run", result) == 0 && result == model);
}

/**
 * @brief Exercise automatic commit, atomic append and a deferred out-of-space error.
 * @param file Private test volume.
 * @param cache Budget for dense images or zero to test ordered sparse runs.
 */
void TimerTest(const std::filesystem::path& file, std::int64_t cache) {
    Options options                = TestOptions();
    options.cache_bytes_           = cache;
    options.compression_           = 0;
    options.writeback_interval_ms_ = -1;
    Volume volume;
    STRATA_EXPECT(volume.Attach(file, options) < 0 && errno == EINVAL);
    options.writeback_interval_ms_ = 60;
    STRATA_EXPECT(volume.Attach(file, options) == 0);
    int fd = volume.Open("/timer", O_CREAT | O_APPEND | O_RDWR);
    STRATA_EXPECT(fd >= 0);

    /*
     * Only PendingBytes is used while waiting. Ordinary reads and stat calls
     * may themselves drain writes, which would mask a broken timer.
     */
    auto wait = [&] {
        auto         end   = std::chrono::steady_clock::now() + std::chrono::seconds(8);
        std::int64_t bytes = 0;
        for (;;) {
            if (volume.PendingBytes(bytes) < 0) {
                return errno;
            }
            if (!bytes) {
                return 0;
            }
            STRATA_EXPECT(std::chrono::steady_clock::now() < end);
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
    };
    std::vector<unsigned char> data(32768, 'a'), actual;
    STRATA_EXPECT(volume.Write(fd, data.data(), data.size()) == 32768);
    STRATA_EXPECT(volume.Write(fd, data.data(), data.size()) == 32768);
    STRATA_EXPECT(volume.Pwrite(fd, "X", 1, 1) == 1);
    std::int64_t pending = 0;
    STRATA_EXPECT(volume.PendingBytes(pending) == 0 && pending > 0);
    STRATA_EXPECT(wait() == 0);
    STRATA_EXPECT(
        volume.ReadFile("/timer", actual) == 0 && actual.size() == 65536 && actual[1] == 'X');

    /*
     * No silent discard or busy loop after failed background I/O.
     */
    STRATA_EXPECT(volume.SetCapacity(std::filesystem::file_size(file)) == 0);
    STRATA_EXPECT(volume.Write(fd, "!", 1) == 1);
    STRATA_EXPECT(wait() == ENOSPC);
    STRATA_EXPECT(volume.Write(fd, "?", 1) < 0 && errno == ENOSPC);
    STRATA_EXPECT(volume.SetCapacity(0) == 0 && volume.Flush() == 0);
    STRATA_EXPECT(volume.Write(fd, "?", 1) == 1 && volume.Fsync(fd) == 0);
    STRATA_EXPECT(volume.PendingBytes(pending) == 0 && pending == 0);
    STRATA_EXPECT(volume.Close(fd) == 0 && volume.ReadFile("/timer", actual) == 0);
    STRATA_EXPECT(actual.size() == 65538 && actual[65536] == '!' && actual.back() == '?');
}

/**
 * @brief Verify that a failed write-back remains available after raising the capacity.
 * @param file Disposable test container.
 * @param cache Whole-file cache budget in bytes.
 */
void RetryTest(const std::filesystem::path& file, std::int64_t cache) {
    Options options          = TestOptions();
    options.workspace_       = true;
    options.writeback_bytes_ = 16384;
    options.cache_bytes_     = cache;
    options.compression_     = 0;
    Volume volume;
    STRATA_EXPECT(volume.Attach(file, options) == 0);
    int                        fd = volume.Open("/retry", O_CREAT | O_RDWR);
    std::vector<unsigned char> expected(65536, 3), actual;
    STRATA_EXPECT(fd >= 0 && volume.Write(fd, expected.data(), expected.size()) == 65536);
    auto size = std::filesystem::file_size(file);
    STRATA_EXPECT(volume.SetCapacity(size) == 0);
    std::fill_n(expected.begin(), 4096, 9);
    STRATA_EXPECT(volume.Pwrite(fd, expected.data(), 4096, 0) == 4096);
    STRATA_EXPECT(volume.Flush() < 0 && errno == ENOSPC);
    STRATA_EXPECT(volume.ReadFile("/retry", actual) == 0 && actual == expected);
    actual.assign(expected.size(), 0);
    STRATA_EXPECT(volume.Pread(fd, actual.data(), actual.size(), 0) == 65536 && actual == expected);
    STRATA_EXPECT(volume.Close(fd) < 0 && errno == ENOSPC);
    STRATA_EXPECT(volume.SetCapacity(0) == 0 && volume.Flush() == 0);
    STRATA_EXPECT(volume.Close(fd) == 0);
    STRATA_EXPECT(volume.ReadFile("/retry", actual) == 0 && actual == expected);
}

}

/**
 * @brief Run the isolated Strata verification suite.
 * @return Zero after successful verification.
 */
int main() {
    /*
     * Isolate every run in a newly created disposable directory.
     */
    auto dir = std::filesystem::temp_directory_path() /
               ("strata-test-" + std::to_string(std::random_device{}()));
    STRATA_EXPECT(std::filesystem::create_directory(dir));

#ifndef STRATA_NO_HISTORY
    DeltaTest(dir / "delta");
    SnapshotTest(dir / "versions");
    HistoryTest(dir / "a");
    RetentionTest(dir / "a");
#endif

    EditTest(dir / "hot", 16384, 4096);
    EditTest(dir / "spill", 1024, 800);
    EditTest(dir / "sparse", 0, 0);
    TailTest(dir / "tails");
    WorkspaceTest(dir / "workspace");
    TimerTest(dir / "timer", 262144);
    TimerTest(dir / "timer-cold", 0);
    WriteBufferTest(dir / "buffered", 262144);
    WriteBufferTest(dir / "buffered-cold", 0);
    RetryTest(dir / "retry", 262144);
    RetryTest(dir / "retry-cold", 0);
    SessionTest(dir / "posix");
    LimitsTest(dir / "limits");
    IsolationTest(dir / "isolation");
    PageCacheTest(dir / "page-cache");
    MutationTest(dir / "uncached", 0);
    MutationTest(dir / "cached", 131072);
    LayoutTest(dir / "layout");
#if defined(STRATA_TEST_FORK)
    CrashTest(dir / "crash");
#endif

    CapacityTest(dir / "b");
    BatchTest(dir / "c");
    EraseTest(dir / "d");
#if defined(STRATA_HAS_OPENSSL) && !defined(STRATA_NO_HISTORY)
    DirectoryShredTest(dir / "tree-shred");
#endif
    std::filesystem::remove_all(dir);
}
