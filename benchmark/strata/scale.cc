/**
 * @file scale.cc
 * @brief Exercise a real multi-million-file namespace without materializing sparse data.
 */

#include "backend.h"

#include "../../components/strata/fs/profile.h"
#include "../../components/strata/fs/volume.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <string_view>

#include <fcntl.h>

#ifndef _WIN32
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

using namespace XOS::Strata;

namespace {

/**
 * @brief One transaction contains a directory and its uniquely named files.
 */
constexpr int kGroup = 1000;

/**
 * @brief Report the exact operation and filesystem errno on failure.
 * @param ok Expected result.
 * @param line Source line of the assertion.
 */
void Verify(bool ok, int line) {
    if (!ok) {
        std::fprintf(stderr, "scale line %d errno %d\n", line, errno);
        std::exit(1);
    }
}

/**
 * @brief Report the high-water mark of this process separately from the engine budget.
 * @param phase Operation completed immediately before sampling.
 */
void Memory(const char* phase) {
#ifndef _WIN32
    rusage usage{};
    Verify(getrusage(RUSAGE_SELF, &usage) == 0, __LINE__);
#ifdef __APPLE__
    constexpr auto kUnit = 1LL;
#else
    constexpr auto kUnit = 1024LL;
#endif
    std::printf("peak_rss_bytes %s %lld\n", phase, usage.ru_maxrss * kUnit);
#else
    static_cast<void>(phase);
#endif
}

/**
 * @brief Produce fixed-width paths, ordered by parent then child.
 * @param index Zero-based file identifier.
 * @return An absolute path in the test volume.
 */
std::string Name(int index) {
    char name[40];
    std::snprintf(name, sizeof(name), "/d%04d/f%03d", index / kGroup, index % kGroup);
    return name;
}
}

#define STRATA_CHECK(test) Verify((test), __LINE__)

/**
 * @brief Create and verify a disposable namespace and sample random lookups after reopen.
 * @param argc Argument count.
 * @param argv File count divisible by one thousand, optionally followed by workspace or crash.
 * @return Zero on success.
 */
int main(int argc, char** argv) {
    int count = argc > 1 ? std::atoi(argv[1]) : 50000;
    STRATA_CHECK(count > 0 && count <= Options{}.max_files_ && count % kGroup == 0);

    /*
     * Reapply the same durability setting when measuring lookups after a clean close.
     */
    Options options         = TestOptions();
    options.workspace_      = argc == 3 && std::string_view(argv[2]) == "workspace";
    options.unsafe_no_sync_ = options.workspace_;
#ifndef STRATA_UNSAFE_BENCH
    if (options.unsafe_no_sync_) {
        std::fputs("This disposable mode requires --strata_unsafe_bench=y.\n", stderr);
        return 1;
    }
#endif
    bool crash = false;
#ifndef _WIN32
    crash = argc == 3 && std::string_view(argv[2]) == "crash";
#endif
    if (argc > 2 && !options.workspace_ && !crash) {
        std::fprintf(stderr, "usage: strata_scale [count [workspace|crash]]\n");
        return 1;
    }

    /*
     * Use a fresh volume for each sample, including creation and post-close verification.
     */
    auto dir = std::filesystem::temp_directory_path() /
               ("strata-scale-" + std::to_string(std::random_device{}()));
    STRATA_CHECK(std::filesystem::create_directory(dir));
    auto file     = dir / "volume";
    using Clock   = std::chrono::steady_clock;
    auto populate = [&] {
        Volume volume;
        STRATA_CHECK(volume.Attach(file, options) == 0);
#ifndef STRATA_NO_PERF
        const bool trace = std::getenv("STRATA_TRACE_BATCHES") != nullptr;
        if (trace) {
            std::fputs(
                "end,batch_ms,commit_ms,sync_ms,merge_ms,read_ms,write_ms,read_bytes,"
                "write_bytes,merge_inputs,merge_pages\n",
                stderr);
        }
#endif
        auto   start   = Clock::now();
        double longest = 0;
        int    last    = 0;
        for (int base = 0; base < count; base += kGroup) {
#ifndef STRATA_NO_PERF
            Detail::Profile stats;
            Detail::current_profile = &stats;
#endif
            const auto begin = Clock::now();
            STRATA_CHECK(volume.Batch([&](Volume& batch) {
                STRATA_CHECK(batch.Mkdir(Name(base).substr(0, 6)) == 0);
                for (int i = base; i < base + kGroup; ++i) {
                    int fd = batch.Open(Name(i), O_CREAT | O_EXCL | O_WRONLY);
                    STRATA_CHECK(fd >= 0 && batch.Close(fd) == 0);
                }
                return 0;
            }) == 0);

            const auto ms = std::chrono::duration<double, std::milli>(Clock::now() - begin).count();
#ifndef STRATA_NO_PERF
            Detail::current_profile = nullptr;
            if (trace) {
                std::fprintf(
                    stderr,
                    "%d,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%llu,%llu,%llu,%llu\n",
                    base + kGroup,
                    ms,
                    stats.commit_ / 1e6,
                    stats.sync_ / 1e6,
                    stats.merge_ / 1e6,
                    stats.index_read_ / 1e6,
                    stats.index_write_ / 1e6,
                    static_cast<unsigned long long>(stats.index_read_bytes_),
                    static_cast<unsigned long long>(stats.index_write_bytes_),
                    static_cast<unsigned long long>(stats.merge_inputs_),
                    static_cast<unsigned long long>(stats.merge_pages_));
            }
            if (ms >= 1000) {
                std::printf(
                    "slow_batch end %d ms %.3f commit_ms %.3f main_sync_ms %.3f\n",
                    base + kGroup,
                    ms,
                    stats.commit_ / 1e6,
                    stats.sync_ / 1e6);
                std::fflush(stdout);
            }
#endif
            if (ms > longest) {
                longest = ms;
                last    = base + kGroup;
            }

            /*
             * Track actual progress and stop before consuming the final host reserve.
             */
            if ((base + kGroup) % 100000 == 0 || base + kGroup == count) {
                auto seconds = std::chrono::duration<double>(Clock::now() - start).count();
                auto space   = std::filesystem::space(dir);
                std::printf(
                    "files %d create %.0f/s elapsed %.2f s volume %llu free %llu\n",
                    base + kGroup,
                    (base + kGroup) / seconds,
                    seconds,
                    static_cast<unsigned long long>(std::filesystem::file_size(file)),
                    static_cast<unsigned long long>(space.available));
                Memory("writer");
                std::fflush(stdout);
                STRATA_CHECK(space.available > (4ULL << 30));
            }
        }
        std::printf("longest_batch end %d ms %.3f\n", last, longest);
        if (count == options.max_files_) {
            STRATA_CHECK(volume.Open("/overflow", O_CREAT | O_WRONLY) < 0 && errno == ENOSPC);
        }
        STRATA_CHECK(volume.Flush() == 0);
        if (crash) {
            /*
             * Report the acknowledged boundary without any subsequent close,
             * rollback or destructor in the process that owns the volume.
             */
            std::fflush(stdout);
            std::_Exit(73);
        }
    };
#ifndef _WIN32
    if (crash) {
        const auto child = fork();
        STRATA_CHECK(child >= 0);
        if (!child) {
            populate();
            std::_Exit(74);
        }
        int status = 0;
        STRATA_CHECK(
            waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 73);
        std::puts("writer exited after flush without close");
    } else
#endif
    {
        populate();
    }

    /*
     * Keep the open cost separate from the timed random probes. Both sessions must
     * leave only the volume itself in the private directory after a clean close.
     */
    auto singleFile = [&] {
        auto entry = std::filesystem::directory_iterator(dir);
        return entry != std::filesystem::directory_iterator{} && entry->path() == file &&
               ++entry == std::filesystem::directory_iterator{};
    };
    STRATA_CHECK(crash || singleFile());
    {
        Volume volume;
        auto   opened = Clock::now();
        STRATA_CHECK(volume.Attach(file, options) == 0);
        auto elapsed = std::chrono::duration<double, std::milli>(Clock::now() - opened).count();
        std::printf("reopen %.3f ms, workspace %s\n", elapsed, options.workspace_ ? "on" : "off");

        /*
         * Sample before probes allocate directory vectors and fill the cache.
         */
        Memory("attach");
        std::fflush(stdout);

        /*
         * Use the same sequence of live paths for all trials.
         */
        auto probe = [&](const char* phase, int range) {
#ifndef STRATA_NO_PERF
            Detail::Profile costs;
            if (std::getenv("STRATA_TRACE_BATCHES")) {
                Detail::current_profile = &costs;
            }
#endif
            std::mt19937 rng(441);
            Version      info;
            auto         start = Clock::now();
            for (int i = 0; i < 100000; ++i) {
                STRATA_CHECK(volume.Stat(Name(rng() % range), info) == 0 && info.size_ == 0);
            }
            auto seconds = std::chrono::duration<double>(Clock::now() - start).count();
            std::printf("%s random stat %.0f/s\n", phase, 100000 / seconds);
#ifndef STRATA_NO_PERF
            if (Detail::current_profile) {
                Detail::current_profile = nullptr;
                std::printf(
                    "%s read_bytes %llu read_ms %.3f\n",
                    phase,
                    static_cast<unsigned long long>(costs.index_read_bytes_),
                    costs.index_read_ / 1e6);
            }
#endif
        };
        probe("reopen", count);
        probe("repeat", count);
        probe("hot-256", 256);

#ifndef STRATA_NO_HISTORY
        /*
         * Isolate snapshot creation from the cost of modifying and restoring 100 names.
         * Roll forward again to confirm that restoration leaves later snapshots intact.
         */
        std::int64_t before = 0, after = 0;
        auto         start = Clock::now();
        STRATA_CHECK(volume.CreateSnapshot(before, "original") == 0);
        auto capture = std::chrono::duration<double, std::micro>(Clock::now() - start).count();
        STRATA_CHECK(volume.Batch([&](Volume& batch) {
            for (int i = 0; i < 100; ++i) {
                STRATA_CHECK(batch.Unlink(Name(i * (count / 100))) == 0);
            }
            return 0;
        }) == 0);
        STRATA_CHECK(volume.CreateSnapshot(after, "removed") == 0);
        start = Clock::now();
        STRATA_CHECK(volume.Rollback(before) == 0);
        auto    restore = std::chrono::duration<double, std::micro>(Clock::now() - start).count();
        Version info;
        for (int i = 0; i < 100; ++i) {
            auto path = Name(i * (count / 100));
            STRATA_CHECK(volume.Stat(path, info) == 0);
            STRATA_CHECK(volume.StatVersion(path, after, info) < 0 && errno == ENOENT);
        }
        STRATA_CHECK(volume.Rollback(after) == 0);
        STRATA_CHECK(volume.Stat(Name(0), info) < 0 && errno == ENOENT);
        STRATA_CHECK(volume.Rollback(before) == 0);
        std::printf("snapshot %.3f us rollback-100 %.3f us\n", capture, restore);
#endif

        /*
         * Enumerate every directory after reopen to verify the full file count.
         */
        std::vector<std::string> entries, expected;
        for (int index = 0; index < kGroup; ++index) {
            expected.push_back(Name(index).substr(7));
        }
        for (int base = 0; base < count; base += kGroup) {
            STRATA_CHECK(volume.Readdir(Name(base).substr(0, 6), entries) == 0);
            STRATA_CHECK(entries == expected);
        }
        Space usage;
        STRATA_CHECK(volume.Usage(usage) == 0);
        if (options.metadata_backend_ == MetadataBackend::LOG) {
            STRATA_CHECK(usage.metadata_log_ < (4LL << 20));
            STRATA_CHECK(
                usage.metadata_memory_ > 0 &&
                usage.metadata_memory_ <= options.metadata_memory_bytes_);
            std::printf(
                "metadata bytes %lld pages %lld log %lld\n",
                static_cast<long long>(usage.metadata_memory_),
                static_cast<long long>(usage.metadata_pages_),
                static_cast<long long>(usage.metadata_log_));
        }
        std::printf("verified %d files\n", count);
    }
    Memory("verified");
    for (int i = 1; i <= 3; ++i) {
        Volume     clean;
        const auto start = Clock::now();
        STRATA_CHECK(clean.Attach(file, options) == 0);
        const auto elapsed = std::chrono::duration<double, std::milli>(Clock::now() - start);
        Version    info;
        STRATA_CHECK(clean.Stat(Name(count - 1), info) == 0 && info.size_ == 0);
        STRATA_CHECK(clean.Stat(Name(0), info) == 0 && info.size_ == 0);
        STRATA_CHECK(clean.Shutdown() == 0);
        std::printf("clean_attach_ms %d %.3f\n", i, elapsed.count());
    }
    STRATA_CHECK(singleFile());
    std::filesystem::remove_all(dir);
    return 0;
}
