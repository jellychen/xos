/**
 * @file perf.cc
 * @brief Native and direct API timings on the same temporary host volume.
 */

#include "backend.h"

#include "../../components/strata/fs/dev.h"
#include "../../components/strata/fs/profile.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <random>

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

using namespace XOS::Strata;

namespace {

/**
 * @brief Terminate a benchmark on any failed operation.
 * @param ok Expected success condition.
 */
void Verify(bool ok) {
    if (!ok) {
        std::perror("benchmark");
        std::exit(1);
    }
}

/**
 * @brief Measure one operation group using a monotonic clock.
 * @param action Benchmark operation run synchronously once.
 * @return Elapsed seconds.
 */
template <typename Action>
double Time(const Action& action) {
    /*
     * Use monotonic time so wall-clock corrections cannot skew a measurement.
     */
    auto start = std::chrono::steady_clock::now();
    action();
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

using Rates = std::array<double, 15>;

/**
 * @brief Wait for the host's durable write boundary on a file or parent directory.
 * @param fd Borrowed open host descriptor.
 */
void Sync(int fd) {
#if defined(__APPLE__)
    Verify(fcntl(fd, F_FULLFSYNC) == 0);
#else
    Verify(fsync(fd) == 0);
#endif
}

/**
 * @brief Measure equivalent host or volume workloads using the same seed.
 * @param dir Private temporary directory on the measured host filesystem.
 * @param volume Borrowed volume, null for native measurements.
 * @param batched Commit each group once on Strata or sync the native descriptor once.
 * @param syncEach Sync every native mutation instead of timing buffered calls.
 * @param staged Time inside batch callbacks, excluding final commit, for diagnostic runs.
 * @param merge Use one Edit revision per file write group while keeping metadata in Batch.
 * @param diagnose Collect per-stage counters for random writes, outside the normal timings.
 * @param buffered Include draining the optional workspace write buffer in the timed region.
 * @param foreground Optional separate rates through the last call before each group barrier.
 * @return Operation rates ordered like the report columns.
 */
Rates Run(
    const std::filesystem::path& dir,
    Volume*                      volume,
    bool                         batched,
    bool                         syncEach,
    bool                         staged     = false,
    bool                         merge      = false,
    bool                         diagnose   = false,
    bool                         buffered   = false,
    Rates*                       foreground = nullptr) {
    /*
     * Each group addresses 128 independent operations over an eight MiB input.
     */
    constexpr int kCount      = 128;
    constexpr int kChunk      = 65536;
    constexpr int kRandom     = 4096;
    constexpr int kReadPasses = 32;

    /*
     * Use identical byte streams and offsets for the native and virtual paths.
     */
    std::uint32_t state  = 126;
    auto          random = [&] {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return state;
    };
    std::vector<unsigned char> bytes(kCount * kChunk);
    for (auto& byte : bytes) {
        byte = random();
    }

    /*
     * Keep the namespace sample independent of backing files and SQLite journals.
     */
    auto folder = volume ? std::string("/files") : (dir / "files").string();
    Verify((volume ? volume->Mkdir(folder) : mkdir(folder.c_str(), 0700)) == 0);
    Verify(!volume || volume->Flush() == 0);
    auto directory = volume ? -1 : open(folder.c_str(), O_RDONLY | O_DIRECTORY);
    Verify(volume || directory >= 0);
    std::vector<std::string> paths;
    std::vector<std::string> moved;
    for (int i = 0; i < kCount; ++i) {
        auto name = "asset-" + std::to_string(i);
        paths.push_back(folder + "/" + name);
        moved.push_back(folder + "/moved-" + std::to_string(i));
    }

    /*
     * Keep one durability boundary per batched workload.
     */
    FileEdit* active = nullptr;

    /*
     * Capture the same requests at two boundaries. Preserve natural checkpoints
     * and any stalls during submission in both rates.
     */
    std::array<double, 9> seconds{};
    std::size_t           recorded = 0;
    auto                  measure  = [&](const auto& operation, int host = -1, bool data = false) {
        double body    = 0;
        double elapsed = Time([&] {
            if (merge && data) {
                Verify(volume->Edit(host, [&](FileEdit& edit) {
                    active = &edit;
                    operation();
                    active = nullptr;
                    return 0;
                }) == 0);
            } else if (batched && volume) {
                Verify(volume->Batch([&](Volume&) {
                    body = Time(operation);
                    return 0;
                }) == 0);
            } else {
                if (foreground) {
                    Verify(recorded < seconds.size());
                    seconds[recorded++] = Time(operation);
                } else {
                    operation();
                }
                if (buffered) {
                    Verify(volume->Flush() == 0);
                }
                if (batched) {
                    Sync(host < 0 ? directory : host);
                }
            }
        });
        return staged ? body : elapsed;
    };

    /*
     * Open and close a new empty file for every prepared name.
     */
    auto create = measure([&] {
        for (auto& path : paths) {
            int fd = volume ? volume->Open(path, O_CREAT | O_RDWR, 0600)
                            : open(path.c_str(), O_CREAT | O_RDWR, 0600);
            Verify(fd >= 0);
            if (syncEach) {
                Sync(fd);
            }
            Verify((volume ? volume->Close(fd) : close(fd)) == 0);
            if (syncEach) {
                Sync(directory);
            }
        }
    });

    /*
     * Copy metadata and directory entries on both sides before mutating names.
     */
    auto lookup = Time([&] {
        for (int pass = 0; pass < kReadPasses; ++pass) {
            for (const auto& name : paths) {
                Version     info;
                struct stat native{};
                Verify((volume ? volume->Stat(name, info) : stat(name.c_str(), &native)) == 0);
            }
        }
    });

    std::vector<std::string> names;
    auto                     listing = Time([&] {
        for (int pass = 0; pass < kCount; ++pass) {
            if (volume) {
                Verify(volume->Readdir(folder, names) == 0);
            } else {
                names.clear();
                auto stream = opendir(folder.c_str());
                Verify(stream != nullptr);
                while (auto entry = readdir(stream)) {
                    if (std::strcmp(entry->d_name, ".") && std::strcmp(entry->d_name, "..")) {
                        names.emplace_back(entry->d_name);
                    }
                }
                Verify(closedir(stream) == 0);
            }
            Verify(names.size() == kCount);
        }
    });

    auto renameTime = measure([&] {
        for (int i = 0; i < kCount; ++i) {
            Verify(
                (volume ? volume->Rename(paths[i], moved[i])
                        : rename(paths[i].c_str(), moved[i].c_str())) == 0);
            if (syncEach) {
                Sync(directory);
            }
        }
    });

    /*
     * Measure logical unlink separately from final storage reclamation.
     */
    auto remove = measure([&] {
        for (auto& path : moved) {
            Verify((volume ? volume->Unlink(path) : unlink(path.c_str())) == 0);
            if (syncEach) {
                Sync(directory);
            }
        }
    });

    if (!volume) {
        Verify(close(directory) == 0);
    }

    /*
     * Reuse the same descriptor for all large-file transfer measurements.
     */
    auto path = volume ? "/large" : (dir / "large").string();
    int  fd   = volume ? volume->Open(path, O_CREAT | O_RDWR, 0600)
                       : open(path.c_str(), O_CREAT | O_RDWR, 0600);
    Verify(fd >= 0 && (!volume || volume->Flush() == 0));

    /*
     * Keep allocation and random offset generation outside the measured loops.
     */
    std::vector<unsigned char> temp(kChunk);
    std::vector<int>           offsets;
    for (int i = 0; i < kCount; ++i) {
        offsets.push_back((random() % (bytes.size() / kRandom)) * kRandom);
    }

    /*
     * Buffered native writes use the ordinary system call. Per-call durability is a separate
     * measurement. Strata commits at the transaction boundary using the selected sync policy.
     */
    auto flush = [&] {
        if (syncEach) {
            Sync(fd);
        }
    };

    /*
     * Vary only request ordering and direction for the transfer groups.
     */
    auto run = [&](bool scatter, bool writing) {
        auto action = [&] {
            for (int iteration = 0; iteration < (writing ? 1 : kReadPasses) * kCount; ++iteration) {
                auto i      = iteration % kCount;
                int  offset = scatter ? offsets[i] : i * kChunk;
                int  size   = scatter ? kRandom : kChunk;
                auto data   = bytes.data() + i * size;
                if (writing) {
                    Verify(
                        (active   ? active->Pwrite(data, size, offset)
                         : volume ? volume->Pwrite(fd, data, size, offset)
                                  : pwrite(fd, data, size, offset)) == size);
                    flush();
                } else {
                    Verify(
                        (volume ? volume->Pread(fd, temp.data(), size, offset)
                                : pread(fd, temp.data(), size, offset)) == size);
                }
            }
        };
        return writing ? measure(action, fd, true) : Time(action);
    };

    /*
     * Verify both full data images outside the timed regions. This catches sparse
     * addressing or offset errors even when a read reports the expected byte count.
     */
    auto check = [&](const std::vector<unsigned char>& expected) {
        for (int i = 0; i < kCount; ++i) {
            auto offset = i * kChunk;
            Verify(
                (volume ? volume->Pread(fd, temp.data(), kChunk, offset)
                        : pread(fd, temp.data(), kChunk, offset)) == kChunk);
            Verify(std::memcmp(temp.data(), expected.data() + offset, kChunk) == 0);
        }
    };
    double sequentialWrite = run(false, true);
    double sequentialRead  = run(false, false);
    check(bytes);

    /*
     * Restrict instrumentation to the complete 128-request random write group.
     * Content bytes exclude pager metadata, the journal and physical device activity.
     */
    Detail::Profile profile;
    if (diagnose && volume) {
        Detail::current_profile = &profile;
    }
    double randomWrite      = run(true, true);
    Detail::current_profile = nullptr;
    if (diagnose && volume) {
        std::printf(
            "profile %s total-us %.2f commits %llu commit-us %.2f writes %llu bytes %llu "
            "content-us %.2f syncs %llu sync-us %.2f\n",
            buffered  ? "buffered"
            : merge   ? "edit"
            : batched ? "batch"
                      : "direct",
            randomWrite * 1e6,
            static_cast<unsigned long long>(profile.commits_),
            profile.commit_ / 1000.0,
            static_cast<unsigned long long>(profile.writes_),
            static_cast<unsigned long long>(profile.bytes_),
            profile.content_ / 1000.0,
            static_cast<unsigned long long>(profile.syncs_),
            profile.sync_ / 1000.0);
    }
    double randomRead = run(true, false);

    /*
     * Measure a single-byte overwrite separately from a full random page write.
     */
    auto expected = bytes;
    for (int i = 0; i < kCount; ++i) {
        std::memcpy(expected.data() + offsets[i], bytes.data() + i * kRandom, kRandom);
    }
    check(expected);

    std::array<unsigned char, kCount> changes{};
    Verify(
        (volume ? volume->Pread(fd, changes.data(), changes.size(), 0)
                : pread(fd, changes.data(), changes.size(), 0)) == kCount);
    for (auto& byte : changes) {
        byte ^= 0xff;
    }

    auto modify = measure(
        [&] {
            for (int i = 0; i < kCount; ++i) {
                Verify(
                    (active   ? active->Pwrite(changes.data() + i, 1, i)
                     : volume ? volume->Pwrite(fd, changes.data() + i, 1, i)
                              : pwrite(fd, changes.data() + i, 1, i)) == 1);
                flush();
            }
        },
        fd,
        true);

    /*
     * Advance from the current end using the ordinary descriptor cursor.
     */
    auto append = measure(
        [&] {
            if (!active) {
                Verify((volume ? volume->Lseek(fd, 0, SEEK_END) : lseek(fd, 0, SEEK_END)) >= 0);
            }

            for (int i = 0; i < kCount; ++i) {
                auto data = bytes.data() + i * kRandom;
                Verify(
                    (active   ? active->Pwrite(data, kRandom, bytes.size() + i * kRandom)
                     : volume ? volume->Write(fd, data, kRandom)
                              : write(fd, data, kRandom)) == kRandom);
                flush();
            }
        },
        fd,
        true);

    /*
     * Shrink in fixed steps without extending the file between samples.
     */
    auto truncateTime = measure(
        [&] {
            for (int i = 0; i < kCount; ++i) {
                auto size = bytes.size() + kRandom * (kCount - i - 1);
                Verify((volume ? volume->Ftruncate(fd, size) : ftruncate(fd, size)) == 0);
                flush();
            }
        },
        fd);

    /*
     * Confirm the suffix and every one-byte change after all 128 shrinks.
     */
    std::copy(changes.begin(), changes.end(), expected.begin());
    check(expected);

    /*
     * Measure a single reduction to zero before repopulating for reclamation.
     */
    auto clear = measure(
        [&] {
            Verify((volume ? volume->Ftruncate(fd, 0) : ftruncate(fd, 0)) == 0);
            flush();
        },
        fd);

    /*
     * Isolate a later delete from the clear's retired links. The resize probe
     * measures this forced maintenance separately and as part of the total.
     */
    if (volume) {
        Verify(volume->Reclaim() == 0);
    }

    /*
     * Truncation does not rewind the cursor. Avoid creating a hole in the reclamation case.
     */
    Verify((volume ? volume->Lseek(fd, 0, SEEK_SET) : lseek(fd, 0, SEEK_SET)) == 0);
    Verify(
        (volume
             ? volume->Write(fd, bytes.data(), bytes.size())
             : write(fd, bytes.data(), bytes.size())) == static_cast<std::int64_t>(bytes.size()));
    Verify((volume ? volume->Close(fd) : close(fd)) == 0);

    /*
     * Compare a whole-file cache hit against open, read and close on a warm host file.
     */
    auto small = volume ? "/small" : (dir / "small").string();
    fd         = volume ? volume->Open(small, O_CREAT | O_RDWR, 0600)
                        : open(small.c_str(), O_CREAT | O_RDWR, 0600);
    Verify(fd >= 0);
    Verify(
        (volume ? volume->Write(fd, bytes.data(), 4096) : write(fd, bytes.data(), 4096)) == 4096);
    Verify((volume ? volume->Close(fd) : close(fd)) == 0);
    auto read = [&] {
        if (volume) {
            Verify(volume->ReadFile(small, temp) == 0 && temp.size() == 4096);
        } else {
            int handle = open(small.c_str(), O_RDONLY);
            Verify(handle >= 0 && ::read(handle, temp.data(), 4096) == 4096 && close(handle) == 0);
        }
    };
    read();

    /*
     * Exclude the warm-up read from the repeated small-file timings.
     */
    auto hot = Time([&] {
        for (int i = 0; i < 10000; ++i) {
            read();
        }
    });

    /*
     * Drop history and reclaim the backing file after logical deletion.
     */
    auto  recycle = Time([&] {
        if (volume) {
            Verify(
                volume->Unlink(path) == 0 && volume->SetRetention(1) == 0 &&
                volume->Reclaim() == 0);
        } else {
            Verify(unlink(path.c_str()) == 0);
            if (syncEach || batched) {
                auto root = open(dir.c_str(), O_RDONLY | O_DIRECTORY);
                Verify(root >= 0);
                Sync(root);
                Verify(close(root) == 0);
            }
        }
    });
    Rates rates{
        kCount / create,
        kCount * kReadPasses / lookup,
        kCount / listing,
        kCount / renameTime,
        kCount / remove,
        kCount / modify,
        kCount / append,
        8 / sequentialWrite,
        8 * kReadPasses / sequentialRead,
        kCount / randomWrite,
        kCount * kReadPasses / randomRead,
        kCount / truncateTime,
        1 / clear,
        1 / recycle,
        10000 / hot};
    if (foreground) {
        /*
         * Map mutation order to the report. Reads and forced reclamation have
         * no extra end-of-group barrier to subtract.
         */
        Verify(recorded == seconds.size());
        *foreground = rates;
        constexpr std::array<int, 9> kSlots{0, 3, 4, 7, 9, 5, 6, 11, 12};
        constexpr std::array<int, 9> kUnits{
            kCount, kCount, kCount, 8, kCount, kCount, kCount, kCount, 1};
        for (std::size_t i = 0; i < seconds.size(); ++i) {
            Verify(seconds[i] > 0);
            (*foreground)[kSlots[i]] = kUnits[i] / seconds[i];
        }
    }
    return rates;
}

}

/**
 * @brief Print per-operation medians and ratios against the native baseline.
 * @param argc Argument count.
 * @param argv Select compare, group-sync, journal, buffered, workspace, profile, buffered-profile
 * or group-sync-profile for a full synchronization timing breakdown.
 * @return Zero after successful verification.
 */
int main(int argc, char** argv) {
    const bool barriers = argc == 2 && std::strcmp(argv[1], "group-sync-profile") == 0;
    const bool trace    = argc == 2 && std::strcmp(argv[1], "buffered-profile") == 0;
    const bool diagnose = barriers || trace || (argc == 2 && std::strcmp(argv[1], "profile") == 0);
    const bool compare  = argc == 2 && std::strcmp(argv[1], "compare") == 0;
    const bool matched =
        compare || barriers || (argc == 2 && std::strcmp(argv[1], "group-sync") == 0);
    const bool journal  = matched || (argc == 2 && std::strcmp(argv[1], "journal") == 0);
    const bool buffered = trace || journal || (argc == 2 && std::strcmp(argv[1], "buffered") == 0);
    const bool workspace =
        diagnose || buffered || (argc == 2 && std::strcmp(argv[1], "workspace") == 0);
    Verify(argc == 1 || workspace);
#ifndef STRATA_UNSAFE_BENCH
    if (workspace && !journal) {
        std::fputs("This disposable mode requires --strata_unsafe_bench=y.\n", stderr);
        return 1;
    }
#endif

    /*
     * Columns correspond to the rate vector returned by Run.
     */
    constexpr const char* kNames[] = {
        "create",
        "stat",
        "readdir-128",
        "rename",
        "unlink",
        "modify-1B",
        "append-4K",
        "seq-W MiB/s",
        "seq-R MiB/s",
        "rand-W 4K",
        "rand-R 4K",
        "truncate",
        "clear",
        "reclaim",
        "hot-read-file"};

    /*
     * Alternate native and volume order. Each trial gets fresh paths. The paired
     * columns always include the same writes and the same byte checks.
     */
    if (compare) {
        std::puts("trial,operation,native_front,native_full,strata_front,strata_full");
        for (int trial = 1; trial <= 3; ++trial) {
            Rates front[2], full[2];
            for (int step = 0; step < 2; ++step) {
                const int i    = (trial + step) % 2;
                auto      root = std::filesystem::temp_directory_path() /
                                 ("strata-pair-" + std::to_string(std::random_device{}()));
                Verify(std::filesystem::create_directory(root));
                if (i) {
                    Dev::WorkspaceVolume directory;
                    Volume               volume;
                    if (std::getenv("STRATA_TEST_WORKSPACES")) {
                        Verify(directory.Open(root / "volume") == Dev::Status::SUCCESS);
                        Verify(
                            directory.CreateWorkspace("bench", volume, TestOptions()) ==
                            Dev::Status::SUCCESS);
                    } else {
                        Verify(volume.Attach(root / "volume", TestOptions()) == 0);
                    }
                    full[i] =
                        Run(root, &volume, false, false, false, false, false, true, &front[i]);
                    Verify(volume.VerifyStorage() == 0 && volume.Shutdown() == 0);
                } else {
                    full[i] =
                        Run(root, nullptr, true, false, false, false, false, false, &front[i]);
                }
                Verify(std::filesystem::remove_all(root) > 0);
            }
            for (std::size_t i = 0; i < full[0].size(); ++i) {
                std::printf(
                    "%d,%s,%.3f,%.3f,%.3f,%.3f\n",
                    trial,
                    kNames[i],
                    front[0][i],
                    full[0][i],
                    front[1][i],
                    full[1][i]);
            }
        }
        return 0;
    }

    /*
     * Workspace mode uses a native reference plus three publication policies.
     * Synchronous mode also measures host syncs, cold writes and staged edits.
     */
    constexpr std::size_t                          kMaxProfiles = 7;
    const std::size_t                              profiles     = workspace ? 4 : kMaxProfiles;
    std::array<std::array<Rates, kMaxProfiles>, 3> samples{};
    for (auto& round : samples) {
        /*
         * Use a fresh temporary directory for each repetition.
         */
        auto dir = std::filesystem::temp_directory_path() /
                   ("strata-perf-" + std::to_string(std::random_device{}()));
        Verify(std::filesystem::create_directory(dir));

        /*
         * Rotate the first profile to reduce ordering effects from drive writeback.
         */
        for (std::size_t step = 0; step < profiles; ++step) {
            auto i      = (step + (workspace ? 1 : 2) * (&round - samples.data())) % profiles;
            auto folder = dir / std::to_string(i);
            Verify(std::filesystem::create_directory(folder));
            if (workspace && i) {
                /*
                 * Include the last commit, using the default on-disk journal when requested.
                 */
                Volume  volume;
                Options options         = TestOptions();
                options.workspace_      = true;
                options.unsafe_no_sync_ = !journal;
                if (!buffered || i != 1) {
                    options.writeback_bytes_ = 0;
                }
                Verify(volume.Attach(folder / "volume", options) == 0);
                round[i] = Run(
                    folder, &volume, i >= 2, false, false, i == 3, diagnose, buffered && i == 1);
            } else if (i < 3) {
                /*
                 * Include an explicit native barrier at the same group boundary as
                 * Strata's Flush. Preserve the historical journal diagnostic mode.
                 */
                round[i] = Run(folder, nullptr, matched || i == 2, i == 1);
            } else {
                Volume  volume;
                Options options    = TestOptions();
                options.workspace_ = false;
                if (i == 5) {
                    options.cache_bytes_ = 0;
                }
                Verify(volume.Attach(folder / "volume", options) == 0);
                round[i] = Run(folder, &volume, i >= 4, false, i == 6);
            }
        }

        std::filesystem::remove_all(dir);
    }

    if (buffered) {
        std::printf(
            "%-9s median          native      buffered         batch         edit buffered/x"
            "      edit/x\n",
            matched   ? "group-sync"
            : journal ? "journal"
                      : "workspace");
    } else if (workspace) {
        std::puts(
            "workspace median          native        direct         batch         edit   direct/x"
            "      edit/x");
    } else {
        std::puts(
            "median of 3 (ops/s)      native   native-sync  native-batch       direct        batch"
            "  batch-no-cache       staged      sync/x     batch/x");
    }
    for (std::size_t i = 0; i < samples[0][0].size(); ++i) {
        /*
         * Select the median independently for each operation and backend.
         */
        std::array<double, kMaxProfiles> rate{};
        for (std::size_t j = 0; j < profiles; ++j) {
            std::array<double, 3> values{samples[0][j][i], samples[1][j][i], samples[2][j][i]};
            std::sort(values.begin(), values.end());
            rate[j] = values[1];
        }

        std::printf(
            "%-18s%13.1f %13.1f %13.1f %12.1f", kNames[i], rate[0], rate[1], rate[2], rate[3]);
        if (workspace) {
            std::printf(" %10.4f %11.4f\n", rate[1] / rate[0], rate[3] / rate[0]);
        } else {
            std::printf(
                " %12.1f %15.1f %12.1f %10.4f %11.4f\n",
                rate[4],
                rate[5],
                rate[6],
                rate[3] / rate[1],
                rate[4] / rate[2]);
        }
    }
}
