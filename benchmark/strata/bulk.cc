/**
 * @file bulk.cc
 * @brief Verify buffered and durable transfers across twice the default content cache.
 */

#include "backend.h"
#include "workspace-fixture.h"

#include <components/strata/fs/dev.h>
#include <components/strata/fs/profile.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string_view>

#include <unistd.h>

namespace {

using namespace XOS::Strata;
using Bytes = std::vector<unsigned char>;
using Clock = std::chrono::steady_clock;

constexpr int kLength = 256 << 20;
constexpr int kChunk  = 64 << 10;
constexpr int kBlock  = 4096;
constexpr int kCount  = 8192;

/**
 * @brief Stop on an I/O failure or a mismatch against the independent byte model.
 * @param valid Checked condition.
 * @param line Source of the failure.
 */
void Check(bool valid, int line) {
    if (!valid) {
        std::fprintf(stderr, "Bulk check failed at %d, errno %d\n", line, errno);
        std::abort();
    }
}

#define STRATA_VERIFY(expr) Check((expr), __LINE__)

/**
 * @brief Run one file lifecycle using the same trace as layerfs-bulk.rs.
 * @param path Unique host path.
 * @param mode APFS or Strata, with buffered or synchronous group boundaries.
 * @param trial One-based sample number.
 * @param reopen Close and reopen the file before reading the random trace twice.
 * @param profileWrites Check the number and elapsed time of main-file sync requests.
 * @param compare Record foreground throughput before the explicit group barrier.
 */
void Run(
    const std::filesystem::path& path,
    std::string_view             mode,
    int                          trial,
    bool                         reopen,
    bool                         profileWrites,
    bool                         compare) {
    bool    native          = mode.starts_with("apfs");
    bool    sync            = mode.ends_with("-sync");
    Options options         = TestOptions();
    options.unsafe_no_sync_ = !native && !sync;
    /*
     * Sweep the copy-on-write granularity without changing the workload size.
     */
    if (const char* kib = std::getenv("STRATA_TEST_PAGE_KIB")) {
        const int size = std::atoi(kib);
        STRATA_VERIFY(size == 16 || size == 32 || size == 64);
        options.page_size_ = size * 1024;
    }
    WorkspaceFixture session;
    Volume           volume;
    STRATA_VERIFY(native || session.Attach(volume, path, options, true));
    int fd = native ? open(path.c_str(), O_CREAT | O_RDWR | O_EXCL, 0600)
                    : volume.Open("/data", O_CREAT | O_RDWR);
    STRATA_VERIFY(fd >= 0);

    /*
     * Inputs are independent of file layout. The random trace touches a subset
     * of the 64 KiB pages and deliberately includes repeated offsets.
     */
    std::uint32_t state  = 126;
    auto          random = [&] {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return state;
    };
    Bytes            image(kLength), changes(kCount * kBlock), output(kChunk);
    std::vector<int> positions(kCount);
    std::generate(image.begin(), image.end(), random);
    for (auto& pos : positions) {
        pos = (random() % (kLength / kBlock)) * kBlock;
    }
    std::generate(changes.begin(), changes.end(), random);

    auto finish = [&] {
        if (!native) {
            STRATA_VERIFY(volume.Flush() == 0);
        } else if (sync) {
#ifdef __APPLE__
            STRATA_VERIFY(fcntl(fd, F_FULLFSYNC) == 0);
#else
            STRATA_VERIFY(fsync(fd) == 0);
#endif
        }
    };
    finish();
    auto measure = [&](const char* name, int units, const auto& operation) {
        /*
         * An explicit Flush can follow earlier drains when the write buffer
         * fills. Include all of them and report read I/O separately in diagnostic mode.
         */
        const bool      trace = profileWrites && !native;
        Detail::Profile profile;
        if (trace) {
            Detail::current_profile = &profile;
        }
        const bool writing = std::string_view(name).ends_with("-W");
        auto       begin   = Clock::now();
        operation();
        auto submitted = Clock::now();
        if (writing) {
            finish();
        }
        auto seconds =
            std::chrono::duration<double>((writing ? Clock::now() : submitted) - begin).count();
        if (compare && writing) {
            const auto front = std::chrono::duration<double>(submitted - begin).count();
            std::printf("front %s %d %s %.3f\n", mode.data(), trial, name, units / front);
        }
        if (trace) {
            Detail::current_profile = nullptr;
            if (!writing) {
                std::fprintf(
                    stderr,
                    "read-profile %s %d %s reads=%llu bytes=%llu groups=%llu\n",
                    mode.data(),
                    trial,
                    name,
                    static_cast<unsigned long long>(profile.reads_),
                    static_cast<unsigned long long>(profile.read_bytes_),
                    static_cast<unsigned long long>(profile.read_groups_));
            }
        }
        if (trace && writing) {
            STRATA_VERIFY(
                profile.commits_ > 0 && profile.syncs_ >= profile.commits_ - profile.wal_appends_);
            if (compare) {
                std::printf(
                    "payload %s %d %s %llu %llu %llu\n",
                    mode.data(),
                    trial,
                    name,
                    static_cast<unsigned long long>(profile.bytes_),
                    static_cast<unsigned long long>(profile.borrowed_bytes_),
                    static_cast<unsigned long long>(profile.writes_));
            }
            std::printf(
                "barriers %s %d %s %llu %llu %.3f %.3f\n",
                mode.data(),
                trial,
                name,
                static_cast<unsigned long long>(profile.commits_),
                static_cast<unsigned long long>(profile.syncs_),
                profile.sync_ / 1000.0,
                seconds * 1e6);
        }
        std::printf("bulk %s %d %s %.3f\n", mode.data(), trial, name, units / seconds);
    };
    auto write = [&](const unsigned char* data, int size, int pos) {
        auto n = native ? pwrite(fd, data, size, pos) : volume.Pwrite(fd, data, size, pos);
        STRATA_VERIFY(n == size);
    };
    Volume* reader = &volume;
    auto    read   = [&](int size, int pos) {
        auto n = native ? pread(fd, output.data(), size, pos)
                        : reader->Pread(fd, output.data(), size, pos);
        STRATA_VERIFY(n == size && std::memcmp(output.data(), image.data() + pos, size) == 0);
    };
    /*
     * Diagnostic scans retain the same byte checks but separate the public
     * read from the independent comparison. Leave the release loop untouched.
     */
    const bool profileScan = profileWrites && !native && std::getenv("STRATA_TEST_SCAN_PROFILE");
    unsigned   pass        = 0;
    auto       scan        = [&] {
        if (!profileScan) {
            for (int pos = 0; pos < kLength; pos += kChunk) {
                read(kChunk, pos);
            }
            return;
        }
        ++pass;
        constexpr int                                 stripe = 16 << 20;
        std::array<Clock::duration, kLength / stripe> transfers{}, comparisons{}, slowest{};
        for (int pos = 0; pos < kLength; pos += kChunk) {
            const auto begin  = Clock::now();
            const auto n      = reader->Pread(fd, output.data(), kChunk, pos);
            const auto copied = Clock::now();
            STRATA_VERIFY(
                n == kChunk && std::memcmp(output.data(), image.data() + pos, kChunk) == 0);
            const auto checked = Clock::now();
            const auto index   = pos / stripe;
            transfers[index] += copied - begin;
            comparisons[index] += checked - copied;
            slowest[index] = std::max(slowest[index], copied - begin);
        }
        for (std::size_t i = 0; i < transfers.size(); ++i) {
            std::fprintf(
                stderr,
                "scan,%d,%u,%zu,%.3f,%.3f,%.3f\n",
                trial,
                pass,
                i,
                std::chrono::duration<double, std::micro>(transfers[i]).count(),
                std::chrono::duration<double, std::micro>(comparisons[i]).count(),
                std::chrono::duration<double, std::micro>(slowest[i]).count());
        }
    };
    auto probe = [&] {
        for (int pos : positions) {
            read(kBlock, pos);
        }
    };

    /*
     * Read rates include full byte comparisons. Apply the expected overwrite
     * sequence outside the write timer, then verify touched and untouched bytes.
     */
    measure("seq-W", kLength >> 20, [&] {
        for (int pos = 0; pos < kLength; pos += kChunk) {
            write(image.data() + pos, kChunk, pos);
        }
    });
    if (reopen) {
        /*
         * Drop every Strata cache by constructing a new volume. Leave the
         * host cache intact on both sides and do not scan before probing.
         */
        STRATA_VERIFY((native ? close(fd) : volume.Close(fd)) == 0);
        STRATA_VERIFY(native || session.Detach(volume));
        Volume reopened;
        reader = &reopened;
        STRATA_VERIFY(native || session.Attach(*reader, path, options, false));
        fd = native ? open(path.c_str(), O_RDONLY) : reader->Open("/data", O_RDONLY);
        STRATA_VERIFY(fd >= 0);
        for (auto phase : {"first", "repeat"}) {
            Detail::Profile profile;
            Detail::current_profile = &profile;
            measure(phase, kCount, probe);
            Detail::current_profile = nullptr;
            if (!native) {
                std::printf(
                    "traffic %s %d %s %llu %llu %llu\n",
                    mode.data(),
                    trial,
                    phase,
                    static_cast<unsigned long long>(profile.reads_),
                    static_cast<unsigned long long>(profile.read_bytes_),
                    static_cast<unsigned long long>(profile.slice_hits_));
            }
        }
        STRATA_VERIFY((native ? close(fd) : reader->Close(fd)) == 0);
        STRATA_VERIFY(native || session.Detach(*reader));
        std::fflush(stdout);
        return;
    }
    measure("seq-R", kLength >> 20, scan);
    measure("rand-R", kCount, probe);
    measure("rand-W", kCount, [&] {
        for (int i = 0; i < kCount; ++i) {
            write(changes.data() + i * kBlock, kBlock, positions[i]);
        }
    });
    for (int i = 0; i < kCount; ++i) {
        std::memcpy(image.data() + positions[i], changes.data() + i * kBlock, kBlock);
    }
    measure("rand-after", kCount, probe);
    measure("scan-after", kLength >> 20, scan);
    STRATA_VERIFY((native ? close(fd) : volume.Close(fd)) == 0);
    if (!native && sync) {
        STRATA_VERIFY(session.Detach(volume));
    }
    std::fflush(stdout);
}

}

/**
 * @brief Rotate profiles and isolate each trial in a fresh file.
 * @param argc Argument count including an optional measurement selector.
 * @param argv Select compare, reopen, sync-profile or group-profile for paired write counters.
 * @return Zero after all requested bytes have been verified.
 */
int main(int argc, char** argv) {
    const bool reopen  = argc == 2 && std::string_view(argv[1]) == "reopen";
    const bool grouped = argc == 2 && std::string_view(argv[1]) == "group-profile";
    const bool profileWrites =
        grouped || (argc == 2 && std::string_view(argv[1]) == "sync-profile");
    const bool compare = grouped || (argc == 2 && std::string_view(argv[1]) == "compare");
    STRATA_VERIFY(argc == 1 || reopen || profileWrites || compare);
    auto root = std::filesystem::temp_directory_path() /
                ("strata-bulk-" + std::to_string(std::random_device{}()));
    STRATA_VERIFY(std::filesystem::create_directory(root));
    std::array modes{
        "apfs",
        "apfs-sync",
        "strata-sync",
#ifdef STRATA_UNSAFE_BENCH
        "strata",
#endif
    };
    for (int trial = 1; trial <= 3; ++trial) {
        for (auto mode : modes) {
            if ((reopen || profileWrites || compare) &&
                !std::string_view(mode).ends_with("-sync")) {
                continue;
            }
            auto path = root / "file";
            Run(path, mode, trial, reopen, profileWrites, compare);
            STRATA_VERIFY(std::filesystem::remove(path));
        }
        std::rotate(modes.begin(), modes.begin() + 1, modes.end());
    }
    STRATA_VERIFY(std::filesystem::remove_all(root) > 0);
    return 0;
}
