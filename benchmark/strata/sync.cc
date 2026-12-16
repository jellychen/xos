/**
 * @file sync.cc
 * @brief Measure foreground writes and completed durability boundaries at fixed group sizes.
 */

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

/**
 * @brief Reuse an 8 MiB file and issue aligned 4 KiB positioned writes.
 */
constexpr int kLength = 8 << 20;
constexpr int kBlock  = 4096;

/**
 * @brief Stop on failed synchronization, missed commits or a byte mismatch.
 * @param valid Required condition.
 * @param line Source line for diagnostics.
 */
void Check(bool valid, int line) {
    if (!valid) {
        std::fprintf(stderr, "Sync check failed at %d, errno %d\n", line, errno);
        std::exit(1);
    }
}

#define STRATA_CHECK(expr) Check((expr), __LINE__)

/**
 * @brief Time one policy and verify the entire final image through a fresh open.
 * @param file Exclusive scratch path for this trial.
 * @param backend Native host, SQLite, buffered LOG or per-request LOG WAL.
 * @param trial One-based trial index shared by every implementation.
 * @param width Number of writes per explicit synchronization request.
 */
void Run(const std::filesystem::path& file, std::string_view backend, int trial, int width) {
    const bool native = backend == "native";
    Options    options;
    options.log_wal_ = backend == "wal";
    options.metadata_backend_ =
        backend == "log" || options.log_wal_ ? MetadataBackend::LOG : MetadataBackend::SQLITE;
    STRATA_CHECK(!options.unsafe_no_sync_);

    /*
     * Generate a deterministic base and noncompressible patches. All engines
     * see identical offsets, duplicate writes and patch contents within a trial.
     */
    std::mt19937     random(5881 + trial);
    Bytes            expected(kLength), input(width * kBlock);
    std::vector<int> positions(width);
    auto             next = [&] { return static_cast<unsigned char>(random()); };
    std::generate(expected.begin(), expected.end(), next);
    std::generate(input.begin(), input.end(), next);

    {
        Volume volume;
        STRATA_CHECK(native || volume.Attach(file, options) == 0);
        const int fd = native ? open(file.c_str(), O_CREAT | O_EXCL | O_RDWR, 0600)
                              : volume.Open("/data", O_CREAT | O_EXCL | O_RDWR, 0600);
        STRATA_CHECK(fd >= 0);
        const bool descriptor = std::getenv("STRATA_TEST_FSYNC") != nullptr;
        auto       write      = [&](const unsigned char* bytes, int size, int offset) {
            STRATA_CHECK(
                (native ? pwrite(fd, bytes, size, offset)
                        : volume.Pwrite(fd, bytes, size, offset)) == size);
        };
        auto flush = [&] {
            if (!native) {
                STRATA_CHECK((descriptor ? volume.Fsync(fd) : volume.Flush()) == 0);
                return;
            }
#ifdef __APPLE__
            STRATA_CHECK(fcntl(fd, F_FULLFSYNC) == 0);
#else
            STRATA_CHECK(fsync(fd) == 0);
#endif
        };
        write(expected.data(), kLength, 0);
        flush();

        /*
         * Bound total traffic for the largest groups. Distinct sequence words
         * prevent successive groups from replaying identical payloads.
         */
        const int groups = width <= 128 ? 40 : width == 512 ? 16 : width == 2048 ? 8 : 4;
        for (int group = 0; group < groups; ++group) {
            for (int i = 0; i < width; ++i) {
                positions[i]  = (random() % (kLength / kBlock)) * kBlock;
                const auto id = static_cast<std::uint64_t>(group) * width + i;
                std::memcpy(input.data() + i * kBlock, &id, sizeof(id));
            }

            /*
             * Include any early internal drains in the write phase. A returned
             * Pwrite alone does not complete the group. Count main-file barriers
             * independently of the application-level Flush call.
             */
            Detail::Profile profile;
            Detail::current_profile = &profile;
            const auto begin        = Clock::now();
            for (int i = 0; i < width; ++i) {
                write(input.data() + i * kBlock, kBlock, positions[i]);
            }
            const auto submitted = Clock::now();
            flush();
            const auto complete     = Clock::now();
            Detail::current_profile = nullptr;
            if (!native) {
                STRATA_CHECK(profile.commits_ > 0 && profile.syncs_ > 0);
                STRATA_CHECK(profile.syncs_ >= profile.commits_ - profile.wal_appends_);
            }

            /*
             * Replay the same order in a separate reference image after timing.
             */
            for (int i = 0; i < width; ++i) {
                std::memcpy(expected.data() + positions[i], input.data() + i * kBlock, kBlock);
            }
            using Microseconds = std::chrono::duration<double, std::micro>;
            std::printf(
                "%s,%d,%d,%d,%.3f,%.3f,%.3f,%llu,%llu,%.3f\n",
                backend.data(),
                trial,
                width,
                group + 1,
                Microseconds(submitted - begin).count(),
                Microseconds(complete - submitted).count(),
                Microseconds(complete - begin).count(),
                static_cast<unsigned long long>(profile.commits_),
                static_cast<unsigned long long>(native ? 1 : profile.syncs_),
                native ? Microseconds(complete - submitted).count() : profile.sync_ / 1000.0);
        }
        STRATA_CHECK((native ? close(fd) : volume.Close(fd)) == 0);
        STRATA_CHECK(native || volume.Shutdown() == 0);
    }

    /*
     * A later read must not be satisfied from the writer's in-process cache.
     */
    Bytes actual(kLength);
    if (native) {
        const int fd = open(file.c_str(), O_RDONLY);
        STRATA_CHECK(fd >= 0 && pread(fd, actual.data(), kLength, 0) == kLength);
        STRATA_CHECK(close(fd) == 0);
    } else {
        Volume volume;
        STRATA_CHECK(volume.Attach(file, options) == 0 && volume.VerifyStorage() == 0);
        STRATA_CHECK(volume.ReadFile("/data", actual) == 0 && volume.Shutdown() == 0);
    }
    STRATA_CHECK(actual == expected);
    std::fflush(stdout);
}

}

/**
 * @brief Rotate backends, starting every trial with its own disposable file.
 * @return Zero after checking all completed writes on every enabled backend.
 */
int main() {
    auto root = std::filesystem::temp_directory_path() /
                ("strata-sync-" + std::to_string(std::random_device{}()));
    STRATA_CHECK(std::filesystem::create_directory(root));
    std::array backends{
        "native",
#ifndef STRATA_NO_SQLITE
        "sqlite",
#endif
#ifndef STRATA_NO_METADATA
        "log",
        "wal",
#endif
    };
    std::puts(
        "backend,trial,writes,group,submit_us,flush_us,total_us,commits,main_syncs,main_sync_us");
    for (int width : {1, 8, 32, 128, 512, 2048, 8192}) {
        if (std::getenv("STRATA_TEST_FSYNC") && width != 1 && width != 128) {
            continue;
        }
        for (int trial = 1; trial <= 3; ++trial) {
            for (auto backend : backends) {
                if (std::getenv("STRATA_TEST_FSYNC") && std::string_view(backend) == "native") {
                    continue;
                }
                auto file = root / "file";
                Run(file, backend, trial, width);
                STRATA_CHECK(std::filesystem::remove(file));
            }
            std::rotate(backends.begin(), backends.begin() + 1, backends.end());
        }
    }
    STRATA_CHECK(std::filesystem::remove(root));
    return 0;
}
