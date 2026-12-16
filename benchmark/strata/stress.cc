/**
 * @file stress.cc
 * @brief Concurrent write-read pairs, synchronization, version retention and verified restarts.
 */

#include "backend.h"
#include "workspace-fixture.h"

#include <components/strata/fs/dev.h>

#include <algorithm>
#include <array>
#include <barrier>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <random>
#include <thread>

#include <unistd.h>

namespace {

using namespace XOS::Strata;
using Bytes = std::vector<unsigned char>;
using Clock = std::chrono::steady_clock;

/**
 * @brief Four disjoint file regions make the expected outcome independent of scheduling.
 */
constexpr int kThreads  = 4;
constexpr int kBytes    = 4096;
constexpr int kSteps    = 1024;
constexpr int kGroups   = 32;
constexpr int kPairs    = kThreads * kSteps * kGroups;
constexpr int kLength   = kThreads * kSteps * kBytes;
constexpr int kVersions = 4;

/**
 * @brief Reusable group rendezvous with an optional standard library barrier control.
 * @details Keep the two waits inside the measured interval. A condition variable
 * wakes parked lanes promptly after a physical flush. Retain the old barrier
 * as an explicit comparison for hosts with slow atomic wait backoff.
 */
class Rendezvous {
public:

    /**
     * @brief Wait for the other participants without crossing a synchronization boundary.
     */
    void Wait() {
        if (standard_) {
            control_.arrive_and_wait();
            return;
        }
        std::unique_lock lock(mutex_);
        const auto       here = generation_;
        if (++arrived_ == kThreads + 1) {
            arrived_ = 0;
            ++generation_;
            lock.unlock();
            ready_.notify_all();
            return;
        }
        ready_.wait(lock, [&] { return generation_ != here; });
    }

private:

    /**
     * @brief Select the historical control once, before any worker starts.
     */
    const bool     standard_ = std::getenv("STRATA_TEST_STD_BARRIER") != nullptr;
    std::barrier<> control_{kThreads + 1};

    /**
     * @brief Wake all participants on the last arrival. Both counters are
     * protected by the mutex and the generation rejects spurious wakeups.
     */
    std::condition_variable ready_;
    std::mutex              mutex_;
    int                     arrived_    = 0;
    int                     generation_ = 0;
};

/**
 * @brief Report the first failed invariant and stop with a nonzero exit.
 * @param ok Required outcome.
 * @param line Source line.
 */
void Check(bool ok, int line) {
    if (!ok) {
        std::fprintf(stderr, "Stress failed at line %d, errno %d\n", line, errno);
        std::abort();
    }
}

#define STRATA_VERIFY(expr) Check((expr), __LINE__)

/**
 * @brief Request the strongest native descriptor barrier used by this benchmark.
 * @param fd Host descriptor.
 */
void Sync(int fd) {
#ifdef __APPLE__
    STRATA_VERIFY(fcntl(fd, F_FULLFSYNC) == 0);
#else
    STRATA_VERIFY(fsync(fd) == 0);
#endif
}

/**
 * @brief Verify a deterministic reference model through concurrent updates and reopen.
 * @param file Temporary host file or volume.
 * @param mode Host, ordinary Strata or Strata with snapshots and manual collection.
 * @param trial One-based sample number.
 * @param compare Also record the combined time within groups without the explicit barriers.
 */
void Run(const std::filesystem::path& file, std::string_view mode, int trial, bool compare) {
    const bool native    = mode == "native" || mode == "apfs-buffered";
    const bool workspace = mode == "apfs-buffered" || mode == "strata-buffered";
    const bool history   = mode == "versions";
    Options    options   = TestOptions();
    if (history) {
        options.retention_ = kVersions;
    }
    options.unsafe_no_sync_ = workspace && !native;
    WorkspaceFixture session;
    Volume           volume;
    STRATA_VERIFY(native || session.Attach(volume, file, options, true));
    int fd = native ? open(file.c_str(), O_CREAT | O_RDWR | O_EXCL, 0600)
                    : volume.Open("/data", O_CREAT | O_RDWR);
    STRATA_VERIFY(fd >= 0);

    /*
     * Reuse a fixed 16 MiB input, changing the first word on every update.
     * Offset generation, allocations and setup sync are outside the measured region.
     */
    std::uint32_t state  = 6821;
    auto          random = [&] {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return state;
    };
    Bytes expected(kLength), input(kLength), actual(kLength);
    for (auto& byte : input) {
        byte = random();
    }
    std::vector<int> positions(kPairs);
    for (auto& position : positions) {
        position = random() % kSteps;
    }
    std::vector<double> latency(kPairs);
    if (native) {
        STRATA_VERIFY(ftruncate(fd, kLength) == 0);
        Sync(fd);
    } else {
        STRATA_VERIFY(volume.Ftruncate(fd, kLength) == 0 && volume.Flush() == 0);
        Bytes warm;
        STRATA_VERIFY(volume.ReadFile("/data", warm) == 0 && warm == expected);
    }

    std::array<std::int64_t, kVersions> versions{};
    std::array<Bytes, kVersions>        saved;
    if (history) {
        for (auto& image : saved) {
            image.resize(kLength);
        }
    }

    /*
     * Write timestamps by lane, then sample them only after all lanes have
     * finished. The next generation cannot start until the driver returns.
     */
    Rendezvous                              phases;
    const bool                              trace = std::getenv("STRATA_TEST_PHASES") != nullptr;
    std::array<Clock::time_point, kThreads> starts{}, ends{};
    Clock::duration                         lastStart{}, afterWork{}, active{};
    std::array<std::thread, kThreads>       workers;
    for (int lane = 0; lane < kThreads; ++lane) {
        workers[lane] = std::thread([&, lane] {
            std::array<unsigned char, kBytes> read{};
            for (int group = 0; group < kGroups; ++group) {
                phases.Wait();
                if (trace) {
                    starts[lane] = Clock::now();
                }
                for (int step = 0; step < kSteps; ++step) {
                    auto index  = (group * kThreads + lane) * kSteps + step;
                    auto pos    = (lane * kSteps + positions[index]) * kBytes;
                    auto source = input.data() + (lane * kSteps + step) * kBytes;
                    std::memcpy(source, &index, sizeof(index));
                    auto begin = Clock::now();
                    STRATA_VERIFY(
                        (native ? pwrite(fd, source, kBytes, pos)
                                : volume.Pwrite(fd, source, kBytes, pos)) == kBytes);
                    STRATA_VERIFY(
                        (native ? pread(fd, read.data(), kBytes, pos)
                                : volume.Pread(fd, read.data(), kBytes, pos)) == kBytes);
                    latency[index] =
                        std::chrono::duration<double, std::micro>(Clock::now() - begin).count();
                    STRATA_VERIFY(std::memcmp(source, read.data(), kBytes) == 0);
                    std::memcpy(expected.data() + pos, source, kBytes);
                    if (history && !lane && step == kSteps / 2) {
                        STRATA_VERIFY(volume.TriggerMaintenance() == 0);
                    }
                }
                if (trace) {
                    ends[lane] = Clock::now();
                }
                phases.Wait();
            }
        });
    }

    /*
     * The workspace profiles omit physical barriers but still finish each logical
     * group. The history profile checks older images and rotates four snapshots.
     */
    Clock::duration foreground{};
    auto            begin = Clock::now();
    for (int group = 0; group < kGroups; ++group) {
        const auto start = Clock::now();
        phases.Wait();
        phases.Wait();
        const auto stop = Clock::now();
        foreground += stop - start;

        /*
         * These intervals can overlap work by another lane. Report them
         * separately and never subtract them from the foreground clock.
         */
        if (trace) {
            lastStart += *std::max_element(starts.begin(), starts.end()) - start;
            afterWork += stop - *std::max_element(ends.begin(), ends.end());
            for (int i = 0; i < kThreads; ++i) {
                active += ends[i] - starts[i];
            }
        }
        if (native) {
            if (!workspace) {
                Sync(fd);
            }
        } else if (history) {
            auto slot = group % kVersions;
            STRATA_VERIFY(volume.WaitForMaintenance() == 0);
            if (versions[slot]) {
                auto pos = group * kBytes;
                STRATA_VERIFY(
                    volume.PreadVersion("/data", versions[slot], actual.data(), kBytes, pos) ==
                    kBytes);
                STRATA_VERIFY(std::memcmp(actual.data(), saved[slot].data() + pos, kBytes) == 0);
            }
            STRATA_VERIFY(volume.CreateSnapshot(versions[slot], "checkpoint") == 0);
            saved[slot] = expected;
        } else {
            STRATA_VERIFY(volume.Flush() == 0);
        }
    }
    auto seconds = std::chrono::duration<double>(Clock::now() - begin).count();
    for (auto& worker : workers) {
        worker.join();
    }
    auto closing = Clock::now();
    if (native) {
        STRATA_VERIFY(close(fd) == 0);
    } else if (workspace) {
        STRATA_VERIFY(volume.Close(fd) == 0);
    } else {
        STRATA_VERIFY(session.Detach(volume) && volume.CanExit());
    }
    auto exitTime = std::chrono::duration<double, std::milli>(Clock::now() - closing).count();

    /*
     * Verify every byte, including unchanged ranges and all retained snapshots.
     */
    if (native) {
        fd = open(file.c_str(), O_RDONLY);
        STRATA_VERIFY(fd >= 0 && pread(fd, actual.data(), kLength, 0) == kLength);
        STRATA_VERIFY(actual == expected && close(fd) == 0);
    } else if (workspace) {
        STRATA_VERIFY(volume.ReadFile("/data", actual) == 0 && actual == expected);
    } else {
        Volume reopened;
        STRATA_VERIFY(
            session.Attach(reopened, file, TestOptions(), false) &&
            reopened.ReadFile("/data", actual) == 0);
        STRATA_VERIFY(actual == expected);
        if (history) {
            std::vector<Snapshot> catalog;
            STRATA_VERIFY(reopened.Snapshots(catalog) == 0 && catalog.size() == kVersions);
            for (int slot = 0; slot < kVersions; ++slot) {
                STRATA_VERIFY(
                    reopened.PreadVersion(
                        "/data", versions[slot], actual.data(), actual.size(), 0) == kLength);
                STRATA_VERIFY(actual == saved[slot]);
            }
        }
        STRATA_VERIFY(session.Detach(reopened));
    }
    if (trace) {
        const auto ms = [](Clock::duration time) {
            return std::chrono::duration<double, std::milli>(time).count();
        };
        std::fprintf(
            stderr,
            "phase %s %d foreground_ms=%.3f last_start_ms=%.3f after_work_ms=%.3f "
            "lane_mean_ms=%.3f\n",
            mode.data(),
            trial,
            ms(foreground),
            ms(lastStart),
            ms(afterWork),
            ms(active) / kThreads);
    }
    if (compare) {
        std::printf(
            "front %s %d %.3f\n",
            mode.data(),
            trial,
            kPairs / std::chrono::duration<double>(foreground).count());
    }
    std::sort(latency.begin(), latency.end());
    std::printf(
        "stress %s %d %d %.6f %.1f %.3f %.3f %.3f %.3f %.3f %.3f\n",
        mode.data(),
        trial,
        kPairs,
        seconds,
        kPairs / seconds,
        latency[kPairs / 2 - 1],
        latency[kPairs * 95 / 100],
        latency[kPairs * 99 / 100],
        latency[kPairs * 999 / 1000],
        latency.back(),
        exitTime);
    std::fflush(stdout);
}

}

/**
 * @brief Rotate load order across independent containers on the same host volume.
 * @param argc Argument count.
 * @param argv Use compare for paired timings or workspace for the disposable VFS comparison.
 * @return Zero after every stress profile passes.
 */
int main(int argc, char** argv) {
    const bool workspace = argc == 2 && std::string_view(argv[1]) == "workspace";
    const bool compare   = argc == 2 && std::string_view(argv[1]) == "compare";
    STRATA_VERIFY(argc == 1 || workspace || compare);
#ifndef STRATA_UNSAFE_BENCH
    if (workspace) {
        std::fputs("This disposable mode requires --strata_unsafe_bench=y.\n", stderr);
        return 1;
    }
#endif
    auto root = std::filesystem::temp_directory_path() /
                ("strata-stress-" + std::to_string(std::random_device{}()));
    STRATA_VERIFY(std::filesystem::create_directory(root));
    std::vector<std::string_view> modes{"native", "grouped", "versions"};
    if (workspace) {
        modes = {"apfs-buffered", "strata-buffered"};
    } else if (compare && TestDefaults()) {
        modes = {"native", "grouped"};
    }
    for (int trial = 1; trial <= 3; ++trial) {
        for (auto mode : modes) {
            auto path = root / "data";
            Run(path, mode, trial, compare);
            STRATA_VERIFY(std::filesystem::remove(path));
        }
        std::rotate(modes.begin(), modes.begin() + 1, modes.end());
    }
    STRATA_VERIFY(std::filesystem::remove_all(root) > 0);
    return 0;
}
