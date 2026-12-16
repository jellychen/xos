/**
 * @file foreground.cc
 * @brief Measure random write and immediate read pairs with durable group completion.
 */

#include <components/strata/fs/dev.h>

#include "../../components/strata/fs/profile.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <random>

#include <unistd.h>

namespace {

using namespace XOS::Strata;
using Clock = std::chrono::steady_clock;
using Bytes = std::vector<unsigned char>;

/**
 * @brief One observation follows each random update to an eight MiB base.
 */
constexpr std::size_t kSize  = 8 * 1024 * 1024;
constexpr std::size_t kPatch = 4096;
constexpr std::size_t kCount = 128;

/**
 * @brief Reject any stale byte or failed operation.
 * @param ok Test assertion.
 * @param line Caller location.
 */
void Check(bool ok, int line) {
    if (!ok) {
        std::fprintf(stderr, "Foreground failed at line %d, errno %d\n", line, errno);
        std::exit(1);
    }
}

#define STRATA_VERIFY(expr) Check((expr), __LINE__)

/**
 * @brief Measure the caller's latency separately from the final durability barrier.
 * @param path Fresh file on the same host volume.
 * @param mode Grouped hot, grouped cold, flush before each read or native.
 */
void Sample(const std::filesystem::path& path, std::string_view mode) {
    const bool native  = mode == "native";
    const bool barrier = mode == "per-read";
    Options    options{.log_wal_ = false};
    options.gc_interval_ms_        = 0;
    options.writeback_interval_ms_ = 0;
    if (mode == "cold") {
        options.cache_bytes_ = 0;
    }

    std::mt19937 random(932);
    Bytes        expected(kSize), input(kPatch * kCount), actual(kSize);
    for (auto& value : expected) {
        value = random();
    }
    for (auto& value : input) {
        value = random();
    }
    std::array<std::size_t, kCount> offsets;
    for (auto& offset : offsets) {
        offset = random() % (kSize / kPatch) * kPatch;
    }

    {
        Volume volume;
        STRATA_VERIFY(native || volume.Attach(path, options) == 0);
        auto fd = native ? open(path.c_str(), O_CREAT | O_EXCL | O_RDWR, 0600)
                         : volume.Open("/data", O_CREAT | O_RDWR);
        STRATA_VERIFY(fd >= 0);
        auto sync = [&] {
            if (!native) {
                STRATA_VERIFY(volume.Flush() == 0);
                return;
            }
#ifdef __APPLE__
            STRATA_VERIFY(fcntl(fd, F_FULLFSYNC) == 0);
#else
            STRATA_VERIFY(fsync(fd) == 0);
#endif
        };
        STRATA_VERIFY(
            (native ? pwrite(fd, expected.data(), kSize, 0)
                    : volume.Pwrite(fd, expected.data(), kSize, 0)) == kSize);
        sync();

        /*
         * Use an independent reader so cursor state cannot supply the result.
         * Validate every pair before a later overwrite could hide a stale read.
         */
        int reader = native ? open(path.c_str(), O_RDONLY) : volume.Open("/data", O_RDONLY);
        STRATA_VERIFY(reader >= 0);
        std::array<double, kCount> delays;
        Detail::Profile            profile;
        Detail::current_profile = &profile;
        const auto start        = Clock::now();
        for (std::size_t i = 0; i < kCount; ++i) {
            auto       position = offsets[i];
            auto       source   = input.data() + i * kPatch;
            const auto begin    = Clock::now();
            STRATA_VERIFY(
                (native ? pwrite(fd, source, kPatch, position)
                        : volume.Pwrite(fd, source, kPatch, position)) == kPatch);
            if (barrier) {
                sync();
            }
            STRATA_VERIFY(
                (native ? pread(reader, actual.data(), kPatch, position)
                        : volume.Pread(reader, actual.data(), kPatch, position)) == kPatch);
            delays[i] = std::chrono::duration<double, std::micro>(Clock::now() - begin).count();
            STRATA_VERIFY(std::equal(source, source + kPatch, actual.begin()));
        }
        const auto submitted = Clock::now();
        sync();
        const auto finish       = Clock::now();
        Detail::current_profile = nullptr;
        STRATA_VERIFY(native || profile.commits_ == (barrier ? kCount : 1));
        std::sort(delays.begin(), delays.end());
        std::printf(
            "pairs %s %.3f %.3f %.3f %.3f %.3f %llu\n",
            mode.data(),
            delays[63],
            delays[126],
            delays.back(),
            std::chrono::duration<double, std::milli>(submitted - start).count(),
            std::chrono::duration<double, std::milli>(finish - start).count(),
            static_cast<unsigned long long>(profile.commits_));
        STRATA_VERIFY((native ? close(reader) : volume.Close(reader)) == 0);
        STRATA_VERIFY((native ? close(fd) : volume.Close(fd)) == 0);
    }

    /*
     * Reopen from disk, verify all changed ranges and the untouched base.
     */
    for (std::size_t i = 0; i < kCount; ++i) {
        std::copy_n(input.data() + i * kPatch, kPatch, expected.begin() + offsets[i]);
    }
    if (native) {
        int fd = open(path.c_str(), O_RDONLY);
        STRATA_VERIFY(fd >= 0 && pread(fd, actual.data(), kSize, 0) == kSize && close(fd) == 0);
    } else {
        Volume reopened;
        STRATA_VERIFY(reopened.Attach(path) == 0 && reopened.ReadFile("/data", actual) == 0);
    }
    STRATA_VERIFY(actual == expected);
}

}

/**
 * @brief Rotate the reference and three Strata variants on a shared host volume.
 * @return Zero after all reads and reopen checks pass.
 */
int main() {
    auto root = std::filesystem::temp_directory_path() /
                ("strata-foreground-" + std::to_string(std::random_device{}()));
    STRATA_VERIFY(std::filesystem::create_directory(root));
    auto       path = root / "data";
    std::array modes{"native", "per-read", "cold", "hot"};
    for (int round = 0; round < 7; ++round) {
        for (auto mode : modes) {
            Sample(path, mode);
            STRATA_VERIFY(std::filesystem::remove(path));
        }
        std::rotate(modes.begin(), modes.begin() + 1, modes.end());
    }
    STRATA_VERIFY(std::filesystem::remove_all(root) > 0);
    return 0;
}
