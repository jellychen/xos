/**
 * @file metadata.cc
 * @brief Contended namespace operations through the actual SQLite-backed Strata volume.
 */

#include "backend.h"

#include "../../components/strata/fs/volume.h"

#include <algorithm>
#include <array>
#include <barrier>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <random>
#include <source_location>
#include <thread>

namespace {

using namespace XOS::Strata;

/**
 * @brief Files per writer. Each undergoes four mutations sharing the same parent directories.
 */
constexpr unsigned kFiles = 256;

/**
 * @brief Stop the benchmark on a failed operation or inconsistent result.
 * @param ok Required condition.
 * @param location Source location of the failed assertion.
 */
void Verify(bool ok, std::source_location location = std::source_location::current()) {
    if (!ok) {
        std::fprintf(
            stderr,
            "Strata metadata check failed at line %u (errno %d).\n",
            location.line(),
            errno);
        std::abort();
    }
}

/**
 * @brief Create, write, rename or unlink one file, with history and search updates enabled.
 * @param volume Shared volume under test.
 * @param phase Operation index from zero through three.
 * @param name Stable filename with a leading slash.
 */
void Change(Volume& volume, unsigned phase, const std::string& name) {
    const auto source      = "/in" + name;
    const auto destination = "/out" + name;
    if (phase < 2) {
        auto fd = volume.Open(source, O_RDWR | (phase ? 0 : O_CREAT | O_EXCL));
        Verify(fd >= 0);
        if (phase) {
            Verify(
                volume.Write(fd, name.data(), name.size()) ==
                static_cast<std::int64_t>(name.size()));
        }
        Verify(volume.Close(fd) == 0);
    } else if (phase == 2) {
        Verify(volume.Rename(source, destination) == 0);
    } else {
        Verify(volume.Unlink(destination) == 0);
    }
}

/**
 * @brief Check every identity after reopening the completed volume.
 * @param path Temporary volume path.
 * @param names Filenames assigned to both writer threads.
 */
void CheckHistory(const std::filesystem::path& path, const std::vector<std::string>& names) {
    Volume volume;
    Verify(volume.Attach(path, TestOptions()) == 0);
    std::vector<std::string> entries;
    Verify(volume.Readdir("/in", entries) == 0 && entries.empty());
    Verify(volume.Readdir("/out", entries) == 0 && entries.empty());

#ifndef STRATA_NO_HISTORY
    /*
     * The two live versions flanking a rename must share their identity and block generation.
     */
    for (const auto& name : names) {
        std::vector<Version> before;
        std::vector<Version> after;
        std::vector<Block>   blocks;
        Verify(volume.History("/in" + name, before) == 0 && before.size() == 1);
        Verify(volume.History("/out" + name, after) == 0 && after.size() == 1);
        Verify(before[0].identity_ == after[0].identity_);
        Verify(volume.Blocks("/out" + name, after[0].snapshot_, blocks) == 0);
        Verify(blocks.size() == 1 && blocks[0].version_ == before[0].version_);
    }
#else
    (void)names;
#endif
}

/**
 * @brief Run four readers and two writers with one ordered barrier per group.
 * @param path New backing file for this pass.
 * @param batch Number of mutations per writer commit, a divisor of kFiles.
 */
void Measure(const std::filesystem::path& path, unsigned batch) {
    /*
     * Exclude name generation, initial formatting and reopen verification from throughput.
     */
    std::vector<std::string> names;
    for (unsigned i = 0; i < 2 * kFiles; ++i) {
        names.push_back("/item-" + std::to_string(i));
    }

    {
        Volume volume;
        Verify(volume.Attach(path, TestOptions()) == 0);
        Verify(volume.Mkdir("/in") == 0 && volume.Mkdir("/out") == 0);

        /*
         * Writers own disjoint files. All six threads contend on the same two directories.
         */
        std::barrier                       gate(6);
        std::array<std::vector<double>, 2> times;
        std::vector<std::thread>           workers;
        auto                               start = std::chrono::steady_clock::now();
        for (unsigned worker = 0; worker < 6; ++worker) {
            workers.emplace_back([&, worker] {
                std::vector<std::string> entries;
                for (unsigned i = 0; i < kFiles * 4; i += batch) {
                    auto phase  = i / kFiles;
                    auto offset = (worker % 2) * kFiles + i % kFiles;
                    gate.arrive_and_wait();
#ifndef STRATA_NO_HISTORY
                    /*
                     * Capture complete workspace views before rename and unlink.
                     * The second barrier keeps both writers behind the snapshot boundary.
                     */
                    if (i == 2 * kFiles || i == 3 * kFiles) {
                        if (worker == 0) {
                            std::int64_t version = 0;
                            Verify(volume.CreateSnapshot(version) == 0);
                        }
                        gate.arrive_and_wait();
                    }
#endif

                    if (worker < 2) {
                        auto begin = std::chrono::steady_clock::now();
                        if (batch == 1) {
                            Change(volume, phase, names[offset]);
                        } else {
                            Verify(volume.Batch([&](Volume& transaction) {
                                for (unsigned n = 0; n < batch; ++n) {
                                    Change(transaction, phase, names[offset + n]);
                                }

                                return 0;
                            }) == 0);
                        }
                        auto elapsed = std::chrono::steady_clock::now() - begin;
                        times[worker].push_back(
                            std::chrono::duration<double, std::milli>(elapsed).count());
                        continue;
                    }

                    /*
                     * Each pair of mutations overlaps seven lookups and one directory listing.
                     * A name may be absent before creation, after a move or after removal.
                     */
                    for (unsigned n = 0; n < 2 * batch; ++n) {
                        if (worker == 5 && n % 2 == 1) {
                            Verify(volume.Readdir(phase < 2 ? "/in" : "/out", entries) == 0);
                            Verify(entries.size() <= names.size());
                        } else {
                            Version info;
                            auto    source = phase < 2 || (phase == 2 && n % 2 == 0);
                            auto    result = volume.Stat(
                                (source ? "/in" : "/out") + names[offset + n / 2], info);
                            Verify(result == 0 || (phase != 1 && errno == ENOENT));
                        }
                    }
                }
            });
        }

        for (auto& thread : workers) {
            thread.join();
        }
        auto seconds =
            std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();

        /*
         * Report end-to-end group latency including lock waits. Small samples use the maximum.
         */
        auto& all = times[0];
        all.insert(all.end(), times[1].begin(), times[1].end());
        std::sort(all.begin(), all.end());
        Verify(all.size() * batch == 8 * kFiles);
        std::printf(
            "group %u total %.0f/s mutations %.0f/s commits %.1f/s group %s %.3f ms\n",
            batch,
            40 * kFiles / seconds,
            8 * kFiles / seconds,
            all.size() / seconds,
            all.size() >= 100 ? "p99" : "max",
            all[all.size() * 99 / 100]);
    }
    CheckHistory(path, names);
}

}

/**
 * @brief Compare synchronous individual commits and two batch sizes.
 * @return Zero after all three rounds and their reopen checks pass.
 */
int main() {
    auto dir = std::filesystem::temp_directory_path() /
               ("strata-metadata-" + std::to_string(std::random_device{}()));
    Verify(std::filesystem::create_directory(dir));

    for (unsigned pass = 0; pass < 3; ++pass) {
        for (auto batch : {1U, 16U, 256U}) {
            Measure(dir / (std::to_string(pass) + "-" + std::to_string(batch)), batch);
        }
    }

    std::filesystem::remove_all(dir);
}
