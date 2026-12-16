/**
 * @file wal-perf.cc
 * @brief Compare foreground acknowledgements and checked group durability for LOG writes.
 */

#include "backend.h"

#include <components/strata/fs/dev.h>
#include <components/strata/fs/profile.h>
#include <components/strata/fs/write-run.h>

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
 * @brief Start with 8 MiB of data. Larger descriptor sets require at least one block per file.
 */
constexpr int kSize  = 8 << 20;
constexpr int kBlock = 4096;

/**
 * @brief Require successful writes, synchronization and exact reopened data.
 * @param valid Required observation.
 * @param line Call site.
 */
void Check(bool valid, int line) {
    if (!valid) {
        std::fprintf(stderr, "WAL benchmark failed at %d, errno %d\n", line, errno);
        std::exit(1);
    }
}

#define STRATA_CHECK(expr) Check((expr), __LINE__)

/**
 * @brief Identify the host baseline separately from the LOG modes.
 */
#ifdef __APPLE__
constexpr auto kNative = "apfs";
#else
constexpr auto kNative = "native";
#endif

/**
 * @brief Exercise the same random trace on alternating file descriptions.
 * @param root Fresh test directory for one trial.
 * @param mode Native, durable per call, buffered or WAL per call.
 * @param trial One-based random trace seed.
 * @param files Number of distinct files sharing the same aggregate working set.
 * @param count Logical calls before the final checked Flush.
 * @param compare Generate the identical xorshift32 workload used by layerfs-multi.rs.
 * @param mixed Include a checked read from a different file through an independent handle.
 * @param cold Reopen the volume before timing, without clearing the OS cache.
 * @param aliases Alternate writes between two independent descriptors per file.
 */
void Run(
    const std::filesystem::path& root,
    std::string_view             mode,
    int                          trial,
    int                          files,
    int                          count,
    bool                         compare,
    bool                         mixed   = false,
    bool                         cold    = false,
    bool                         aliases = false) {
    const bool native = mode == kNative;
    Options    options;
    if (mode == "default" || mode == "limit64" || mode == "fixed") {
        options = TestOptions();
        if (mode == "limit64") {
            options.writeback_files_ = 64;
        } else if (mode == "fixed") {
            options.writeback_files_ = 32768;
        }
    } else {
        options.metadata_backend_ =
            mode == "sqlite" ? MetadataBackend::SQLITE : MetadataBackend::LOG;
        options.log_wal_               = mode == "wal";
        options.workspace_             = mode != "sync";
        options.writeback_interval_ms_ = 0;
        options.gc_interval_ms_        = 0;
    }

    /*
     * Compare first-touch costs on newly created volumes. Keep the standard
     * multi-file write comparison independent of this optional page sweep.
     */
    if (const char* kib = std::getenv("STRATA_TEST_PAGE_KIB"); mixed && kib) {
        char*      end  = nullptr;
        const auto size = std::strtol(kib, &end, 10);
        STRATA_CHECK(!*end && (size == 4 || size == 8 || size == 16 || size == 32 || size == 64));
        options.page_size_ = size * 1024;
    }
    const bool spill = mixed && count == 65536 && std::getenv("STRATA_TEST_SPILL");
    if (spill) {
        /*
         * Half the working set cannot retain all eight MiB of live data.
         * Use this trace to measure unavoidable foreground group commits.
         */
        options.writeback_bytes_ = kSize / 2;
        if (const auto* text = std::getenv("STRATA_TEST_SPILL_MIB")) {
            char*      end = nullptr;
            const auto mib = std::strtol(text, &end, 10);
            STRATA_CHECK(end != text && !*end && mib >= 0 && mib <= 1024);
            options.spill_wal_bytes_ = mib * (1LL << 20);
        }
        if (mode == "ordered") {
            options.spill_wal_bytes_ = 0;
        }
        if (std::getenv("STRATA_TEST_SMALL_CACHE")) {
            options.cache_bytes_ = 1 << 20;
        }
    }
    STRATA_CHECK(!options.unsafe_no_sync_ && std::filesystem::create_directory(root));

    /*
     * Precompute distinct payloads, traces and the independent reference image.
     */
    const auto       size   = std::max(kSize, files * kBlock);
    const auto       length = size / files;
    std::mt19937     random(7613 + trial);
    Bytes            expected(size), inputs(count * kBlock);
    std::vector<int> positions(count);
    std::uint32_t    state = 7613 + trial;
    auto             next  = [&]() -> std::uint32_t {
        if (!compare) {
            return random();
        }
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return state;
    };
    auto byte = [&] { return static_cast<unsigned char>(next()); };
    std::generate(expected.begin(), expected.end(), byte);
    std::generate(inputs.begin(), inputs.end(), byte);
    for (auto& pos : positions) {
        pos = (next() % (length / kBlock)) * kBlock;
    }

    Volume               seeded, reopened;
    Volume*              active = &seeded;
    Dev::WorkspaceVolume directory;
    const bool           nested = !native && std::getenv("STRATA_TEST_WORKSPACES");
    const auto           attach = [&](Volume& volume, bool create) {
        if (native) {
            return true;
        }
        if (!nested) {
            return volume.Attach(root / "volume", options) == 0;
        }
        if (directory.Open(root / "volume", options.cache_bytes_) != Dev::Status::SUCCESS) {
            return false;
        }
        const auto result = create ? directory.CreateWorkspace("bench", volume, options)
                                   : directory.OpenWorkspace("bench", volume, options);
        return result == Dev::Status::SUCCESS;
    };
    const auto detach = [&](Volume& volume) {
        return native || (volume.Shutdown() == 0 &&
                          (!nested || directory.Shutdown() == Dev::Status::SUCCESS));
    };
    STRATA_CHECK(attach(seeded, true));
    std::vector<int> descriptors(files), readers(files);
    auto             sync = [&] {
        if (native) {
            for (int i = 0; i < files; ++i) {
#ifdef __APPLE__
                STRATA_CHECK(fcntl(descriptors[i], F_FULLFSYNC) == 0);
#else
                STRATA_CHECK(fsync(descriptors[i]) == 0);
#endif
            }
        } else {
            STRATA_CHECK(active->Flush() == 0);
        }
    };
    auto write = [&](int fd, const unsigned char* bytes, int size, int pos) {
        STRATA_CHECK(
            (native ? pwrite(fd, bytes, size, pos) : active->Pwrite(fd, bytes, size, pos)) == size);
    };
    for (int i = 0; i < files; ++i) {
        const auto name = std::to_string(i);
        descriptors[i]  = native ? open((root / name).c_str(), O_CREAT | O_EXCL | O_RDWR, 0600)
                                 : active->Open("/" + name, O_CREAT | O_RDWR);
        STRATA_CHECK(descriptors[i] >= 0);
        write(descriptors[i], expected.data() + i * length, length, 0);
    }
    sync();

    /*
     * The mixed trace reads the preceding file, sometimes at the most recent
     * write and otherwise at an independent location. Build the exact expected
     * bytes before timing so stale, partial and overlapping updates are detected.
     */
    Bytes               probes, output;
    std::vector<int>    offsets;
    std::vector<double> latency;
    if (mixed) {
        if (cold) {
            for (int i = 0; i < files; ++i) {
                STRATA_CHECK((native ? close(descriptors[i]) : active->Close(descriptors[i])) == 0);
            }
            STRATA_CHECK(detach(*active));
            active = &reopened;
            STRATA_CHECK(attach(*active, false));
        }
        for (int i = 0; i < files; ++i) {
            const auto name = std::to_string(i);
            if (cold) {
                descriptors[i] =
                    native ? open((root / name).c_str(), O_RDWR) : active->Open("/" + name, O_RDWR);
            }
            const int access = aliases ? O_RDWR : O_RDONLY;
            readers[i] =
                native ? open((root / name).c_str(), access) : active->Open("/" + name, access);
            STRATA_CHECK(descriptors[i] >= 0 && readers[i] >= 0);
        }
        probes.resize(count * kBlock);
        offsets.resize(count);
        output.resize(kBlock);
        latency.resize(count);
        for (int i = 0; i < count; ++i) {
            std::memcpy(
                expected.data() + i % files * length + positions[i],
                inputs.data() + i * kBlock,
                kBlock);
            offsets[i]  = i % 3 == 1 ? positions[i - 1]
                                     : static_cast<int>(next() % (length / kBlock)) * kBlock;
            auto source = (i + files - 1) % files * length + offsets[i];
            std::memcpy(probes.data() + i * kBlock, expected.data() + source, kBlock);
        }
    }

    /*
     * Count actual host barriers, including checkpoints before the final Flush.
     */
    Detail::Profile profile;
    Detail::current_profile = &profile;
    const auto start        = Clock::now();
    for (int i = 0; i < count; ++i) {
        const auto  begin   = mixed ? Clock::now() : Clock::time_point{};
        const auto& writers = aliases && (i / files) % 2 ? readers : descriptors;
        write(writers[i % files], inputs.data() + i * kBlock, kBlock, positions[i]);
        if (mixed) {
            const int  fd = readers[(i + files - 1) % files];
            const auto n  = native ? pread(fd, output.data(), kBlock, offsets[i])
                                   : active->Pread(fd, output.data(), kBlock, offsets[i]);
            STRATA_CHECK(
                n == kBlock && !std::memcmp(output.data(), probes.data() + i * kBlock, kBlock));
            latency[i] = std::chrono::duration<double, std::micro>(Clock::now() - begin).count();
        }
    }
    const auto submitted    = Clock::now();
    const auto early        = profile.syncs_;
    const auto earlyTime    = profile.sync_;
    const auto earlyCommit  = profile.commit_;
    const auto earlyContent = profile.content_;
    const auto earlyBytes   = profile.bytes_;
    const auto earlyMerge   = profile.merge_;
    sync();
    const auto finished     = Clock::now();
    Detail::current_profile = nullptr;
    STRATA_CHECK(native || profile.syncs_ > 0);
    if (options.log_wal_) {
        STRATA_CHECK(profile.commits_ == static_cast<unsigned>(count) && profile.wal_appends_);
    } else if (mode == "limit64") {
        /*
         * The explicit control should cross the file limit every 64 writes.
         * A background timer can finish a group on another thread.
         */
        STRATA_CHECK(files <= 64 ? !early && profile.commits_ == 1 : profile.commits_ > 1);
    } else if (compare && !native && mode != "default" && mode != "fixed") {
        /*
         * Only byte pressure can trigger an early sync in these timed traces.
         * Include such stalls in both the per-pair latency and foreground rate.
         */
        if (spill) {
            STRATA_CHECK((early || profile.private_commits_) && profile.commits_ > 1);
        } else {
            STRATA_CHECK(!early && profile.commits_ == 1);
        }
    }

    /*
     * Verify every touched and untouched byte in a separate volume instance.
     */
    for (int i = 0; !mixed && i < count; ++i) {
        std::memcpy(
            expected.data() + i % files * length + positions[i],
            inputs.data() + i * kBlock,
            kBlock);
    }
    for (int i = 0; i < files; ++i) {
        STRATA_CHECK((native ? close(descriptors[i]) : active->Close(descriptors[i])) == 0);
    }
    if (mixed) {
        for (int i = 0; i < files; ++i) {
            STRATA_CHECK((native ? close(readers[i]) : active->Close(readers[i])) == 0);
        }
    }
    STRATA_CHECK(detach(*active));
    Volume reader;
    STRATA_CHECK(attach(reader, false) && (native || reader.VerifyStorage() == 0));
    Bytes actual(length);
    for (int i = 0; i < files; ++i) {
        const auto name = std::to_string(i);
        if (native) {
            const auto fd = open((root / name).c_str(), O_RDONLY);
            STRATA_CHECK(
                fd >= 0 && pread(fd, actual.data(), length, 0) == length && close(fd) == 0);
        } else {
            STRATA_CHECK(reader.ReadFile("/" + name, actual) == 0);
        }
        STRATA_CHECK(
            actual.size() == static_cast<unsigned>(length) &&
            !std::memcmp(actual.data(), expected.data() + i * length, length));
    }
    STRATA_CHECK(detach(reader));
    const auto stored = spill && !native ? std::filesystem::file_size(root / "volume") : 0;
    STRATA_CHECK(std::filesystem::remove_all(root) > 0);

    const double submit = std::chrono::duration<double>(submitted - start).count();
    const double total  = std::chrono::duration<double>(finished - start).count();
    if (mixed && !native && std::getenv("STRATA_TEST_STAGE_TIMES")) {
        if (profile.private_commits_) {
            std::fprintf(
                stderr,
                "private,%s,%d,%d,%llu\n",
                cold ? "reopen" : "warm",
                trial,
                files,
                static_cast<unsigned long long>(profile.private_commits_));
        }

        /*
         * Report outside the timed region. The native sync and metadata
         * merge counters are contained in the pager commit interval.
         */
        std::fprintf(
            stderr,
            "%s,%d,%d,%d,%.6f,%.6f,%.6f,%.6f,%.6f,%llu,%.6f,%.6f,%.6f,%.6f,%.6f,%llu\n",
            cold ? "reopen" : "warm",
            trial,
            files,
            count,
            submit * 1000,
            earlyCommit / 1e6,
            earlyTime / 1e6,
            earlyMerge / 1e6,
            earlyContent / 1e6,
            static_cast<unsigned long long>(earlyBytes),
            (total - submit) * 1000,
            (profile.commit_ - earlyCommit) / 1e6,
            (profile.sync_ - earlyTime) / 1e6,
            (profile.merge_ - earlyMerge) / 1e6,
            (profile.content_ - earlyContent) / 1e6,
            static_cast<unsigned long long>(profile.bytes_ - earlyBytes));
    }
    if (mixed) {
        std::sort(latency.begin(), latency.end());
        if (spill) {
            /*
             * Early barriers affect fewer than one percent of the operations.
             * Include the actual stall count and time spent beyond one millisecond.
             */
            const auto severe =
                latency.end() - std::lower_bound(latency.begin(), latency.end(), 10000.0);
            std::printf(
                "%llu,%zu,",
                static_cast<unsigned long long>(stored),
                static_cast<std::size_t>(severe));
            const auto first = std::lower_bound(latency.begin(), latency.end(), 1000.0);
            double     wait  = 0;
            for (auto it = first; it != latency.end(); ++it) {
                wait += *it;
            }
            const auto stalls = static_cast<std::size_t>(latency.end() - first);
            const auto slow   = stalls ? first[(stalls * 95 + 99) / 100 - 1] : 0.0;
            std::printf(
                "%zu,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,",
                stalls,
                wait / 1000.0,
                latency[(999 * count + 999) / 1000 - 1],
                latency[(9999 * count + 9999) / 10000 - 1],
                slow / 1000.0,
                earlyTime / 1e6,
                earlyCommit / 1e6);
        }
        std::printf(
            "%s,%llu,%llu,%.3f,%.3f,%.3f,",
            cold ? "reopen" : "warm",
            static_cast<unsigned long long>(profile.reads_),
            static_cast<unsigned long long>(profile.read_bytes_),
            latency[(count - 1) / 2],
            latency[(99 * count + 99) / 100 - 1],
            latency.back());
    }
    std::printf(
        "%s,%d,%d,%d,%.3f,%.3f,%.3f,%llu,%llu,%llu\n",
        mode.data(),
        trial,
        files,
        count,
        count / submit,
        count / total,
        (total - submit) * 1000,
        static_cast<unsigned long long>(profile.wal_appends_),
        static_cast<unsigned long long>(early),
        static_cast<unsigned long long>(native ? files : profile.syncs_));
    std::fflush(stdout);
}

}

/**
 * @brief Rotate implementations and include long streams that cross multiple checkpoints.
 * @param argc Argument count.
 * @param argv Select compare, mixed, mixed-long, wide, limit64, fixed or handles.
 * @return Zero after all reopened contents match.
 */
int main(int argc, char** argv) {
    const bool compare  = argc == 2 && std::string_view(argv[1]) == "compare";
    const bool pressure = argc == 2 && std::string_view(argv[1]) == "mixed-long";
    const bool mixed    = pressure || (argc == 2 && std::string_view(argv[1]) == "mixed");
    const bool handles  = argc == 2 && std::string_view(argv[1]) == "handles";
    const bool limited  = argc == 2 && std::string_view(argv[1]) == "limit64";
    const bool fixed    = argc == 2 && std::string_view(argv[1]) == "fixed";
    const bool wide     = limited || fixed || (argc == 2 && std::string_view(argv[1]) == "wide");
    STRATA_CHECK(argc == 1 || compare || mixed || handles || wide);
    auto       root     = std::filesystem::temp_directory_path() /
                          ("strata-wal-perf-" + std::to_string(std::random_device{}()));
    const bool defaults = TestDefaults();
    STRATA_CHECK(
        !defaults || (!std::getenv("STRATA_TEST_SPILL") && !std::getenv("STRATA_TEST_PAGE_KIB")));
    /*
     * Reuse the same positions and independent reference bytes for a native-only
     * control, including one host barrier per file at the end of each batch.
     */
    const auto profile = std::getenv("STRATA_TEST_NATIVE_ONLY") ? kNative : "default";
    if (wide) {
        /*
         * Exercise both sides of the old, intermediate and new file limits.
         * The 65-file case also exercises a partial final page.
         */
        STRATA_CHECK(defaults && !std::getenv("STRATA_TEST_NATIVE_ONLY"));
        std::fprintf(stderr, "Writer slot size %zu bytes\n", sizeof(Detail::WriteRun));
        std::puts(
            "state,host_reads,host_read_bytes,p50_us,p99_us,max_us,mode,trial,files,pairs,"
            "front_pairs_s,full_pairs_s,flush_ms,wal_appends,early_syncs,total_syncs");
        for (int trial = 1; trial <= 3; ++trial) {
            for (int files :
                 {64,
                  65,
                  128,
                  256,
                  512,
                  1024,
                  2048,
                  2049,
                  4096,
                  4097,
                  8192,
                  16384,
                  16385,
                  32768,
                  32769,
                  65536}) {
                if (fixed && files < 16384) {
                    continue;
                }
                /*
                 * Preserve the original 8192-pair trace and touch every file
                 * in the additional traces on both sides of the hard limit.
                 */
                const int  count = files <= 8192 ? 8192 : files <= 32768 ? 32768 : 65536;
                const auto mode  = fixed ? "fixed" : limited ? "limit64" : profile;
                Run(root, mode, trial, files, count, true, true);
                Run(root, mode, trial, files, count, true, true, true);
            }
        }
        return 0;
    }
    if (handles) {
        /*
         * Use shipping defaults. Large single-file traces exceed the cumulative
         * write budget while repeatedly covering the same eight MiB working set.
         */
        STRATA_CHECK(defaults && !std::getenv("STRATA_TEST_SPILL"));
        std::puts(
            "writers,state,host_reads,host_read_bytes,p50_us,p99_us,max_us,mode,trial,files,"
            "pairs,front_pairs_s,full_pairs_s,flush_ms,wal_appends,early_syncs,total_syncs");
        for (int trial = 1; trial <= 3; ++trial) {
            for (int files : {1, 8}) {
                for (bool cold : {false, true}) {
                    std::printf("2,");
                    Run(root, "default", trial, files, 128, true, true, cold, true);
                    std::printf("1,");
                    Run(root, "default", trial, files, 65536, true, true, cold);
                }
            }
        }
        return 0;
    }
    if (mixed) {
        /*
         * Compare identical seeds in one executable and alternate the two
         * LOG policies to reduce the impact of changing host sync latency.
         */
        const bool controls = pressure && std::getenv("STRATA_TEST_SPILL") &&
                              std::getenv("STRATA_TEST_SPILL_CONTROL");
        std::array modes{kNative, "sqlite", "buffered", "ordered"};
        if (pressure && std::getenv("STRATA_TEST_SPILL")) {
            std::printf(
                "volume_bytes,stalls_10ms,stalls_1ms,stall_ms,p999_us,p9999_us,stall_p95_ms,"
                "early_sync_ms,early_commit_ms,");
        }
        std::puts(
            "state,host_reads,host_read_bytes,p50_us,p99_us,max_us,mode,trial,files,pairs,"
            "front_pairs_s,full_pairs_s,flush_ms,wal_appends,early_syncs,total_syncs");
        for (int trial = 1; trial <= 3; ++trial) {
            for (int files : {8, 64}) {
                for (int count : {128, 8192, 65536}) {
                    if (pressure != (count == 65536)) {
                        continue;
                    }
                    if (defaults) {
                        Run(root, profile, trial, files, count, true, true);
                        Run(root, profile, trial, files, count, true, true, true);
                        continue;
                    }
                    for (auto mode : modes) {
                        const auto policy = std::string_view(mode);
                        if ((!SupportsBackend(MetadataBackend::SQLITE) && policy == "sqlite") ||
                            (!controls && policy == "ordered") ||
                            (std::getenv("STRATA_TEST_LOG_ONLY") && policy != "buffered" &&
                             policy != "ordered")) {
                            continue;
                        }
                        Run(root, mode, trial, files, count, true, true, false);
                        if (std::string_view(mode) != kNative) {
                            Run(root, mode, trial, files, count, true, true, true);
                        }
                    }
                }
            }
            if (controls) {
                std::swap(modes[2], modes[3]);
            } else {
                std::rotate(modes.begin(), modes.begin() + 1, modes.begin() + 3);
            }
        }
        return 0;
    }
    std::array modes{kNative, compare ? "sqlite" : "sync", "buffered", "wal"};
    std::puts(
        "mode,trial,files,writes,foreground_ops_s,through_flush_ops_s,flush_ms,wal_appends,early_"
        "syncs,total_syncs");
    for (int trial = 1; trial <= 3; ++trial) {
        for (int files : {1, 8}) {
            if (defaults) {
                Run(root, profile, trial, files, 128, compare);
                Run(root, profile, trial, files, 8192, compare);
                continue;
            }
            for (auto mode : modes) {
                if (!SupportsBackend(MetadataBackend::SQLITE) &&
                    std::string_view(mode) == "sqlite") {
                    continue;
                }
                Run(root, mode, trial, files, 128, compare);
                if (compare || std::string_view(mode) == "wal" ||
                    std::string_view(mode) == kNative ||
                    (files == 1 && std::string_view(mode) != "sync")) {
                    Run(root, mode, trial, files, 8192, compare);
                }
            }
        }
        std::rotate(modes.begin(), modes.begin() + 1, modes.end());
    }
    return 0;
}
