/**
 * @file paths.cc
 * @brief Compare path-based operations with the companion LayerFS SDK experiment.
 */

#include "backend.h"

#include "../../components/strata/fs/volume.h"
#include "../../components/strata/fs/profile.h"

#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

using namespace XOS::Strata;

namespace {

/**
 * @brief The SDK probe uses identical read and mutation counts and five-byte strings.
 */
constexpr int kReads  = 1024;
constexpr int kWrites = 128;
constexpr int kBytes  = 5;

/**
 * @brief Stop the run on any invalid observation.
 * @param valid Condition required by the operation.
 */
void Verify(bool valid) {
    if (!valid) {
        std::perror("path comparison");
        std::abort();
    }
}

/**
 * @brief Time one operation family including checks and excluding setup.
 * @param operation Human-readable operation name.
 * @param count Iterations in the timed region.
 * @param action Synchronous operation accepting its zero-based index.
 */
template <typename Action>
void Measure(const char* operation, int count, const Action& action) {
    auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < count; ++i) {
        action(i);
    }
    auto elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    std::printf("%s %.2f/s\n", operation, count / elapsed);
}

/**
 * @brief Run a stat, a whole-file read and a five-byte replacement by path.
 * @param root Private benchmark directory.
 * @param volume Borrowed Strata volume or null for the host filesystem.
 * @param durable Request a host sync after each native overwrite.
 * @param history Publish and then query a separate workspace snapshot for each replacement.
 */
void Run(const std::filesystem::path& root, Volume* volume, bool durable, bool history = false) {
    const std::string name     = "/hello";
    auto              native   = root / (durable ? "sync" : "buffered");
    auto              openFile = [&](int flags) {
        return volume ? volume->Open(name, flags) : open(native.c_str(), flags, 0644);
    };
    auto closeFile = [&](int fd) { Verify((volume ? volume->Close(fd) : close(fd)) == 0); };
    int  initial   = openFile(O_CREAT | O_WRONLY);
    Verify(
        initial >= 0 && (volume ? volume->Write(initial, "hello", kBytes)
                                : write(initial, "hello", kBytes)) == kBytes);
    closeFile(initial);
    Verify(!history || (volume && volume->Flush() == 0));

    /*
     * Precompute every replacement and warm the current inode before timing each family.
     */
    std::array<std::array<char, kBytes + 1>, kWrites> input{};
    for (int i = 0; i < kWrites; ++i) {
        std::snprintf(input[i].data(), kBytes + 1, "%05d", i);
    }
    std::vector<unsigned char> data(kBytes);
    Version                    info;
    struct stat                status{};
    for (int pass = 0; pass < 3; ++pass) {
        std::printf(
            "%s pass %d\n",
            volume    ? "strata"
            : durable ? "native-sync"
                      : "native",
            pass + 1);
        Measure("file.stat", kReads, [&](int) {
            if (volume) {
                Verify(volume->Stat(name, info) == 0 && info.size_ == kBytes);
            } else {
                Verify(stat(native.c_str(), &status) == 0 && status.st_size == kBytes);
            }
        });

        Measure("file.read", kReads, [&](int) {
            if (volume) {
                Verify(volume->ReadFile(name, data) == 0 && data.size() == kBytes);
            } else {
                auto fd = openFile(O_RDONLY);
                Verify(fd >= 0 && read(fd, data.data(), kBytes) == kBytes);
                closeFile(fd);
            }
            Verify(data[0] == (pass ? '0' : 'h'));
        });

        std::array<std::int64_t, kWrites> ids{};
        Detail::Profile                   profile;
        Detail::current_profile = volume ? &profile : nullptr;
        auto start              = Detail::Timestamp();
        Measure("file.write", kWrites, [&](int index) {
            int  fd    = openFile(O_WRONLY);
            auto bytes = input[index].data();
            Verify(
                fd >= 0 &&
                (volume ? volume->Write(fd, bytes, kBytes) : write(fd, bytes, kBytes)) == kBytes);
            if (!volume && durable) {
#ifdef __APPLE__
                Verify(fcntl(fd, F_FULLFSYNC) == 0);
#else
            Verify(fsync(fd)==0);
#endif
            }
            closeFile(fd);
            if (history) {
                Verify(volume->CreateSnapshot(ids[index], "replace") == 0);
            }
        });
        if (history) {
            /*
             * Check each historical result against its input even after later
             * replacements have changed the current view of the path.
             */
            Detail::current_profile = nullptr;
            Measure("file.read-version", kReads, [&](int request) {
                const auto index = request % kWrites;
                Verify(volume->PreadVersion(name, ids[index], data.data(), kBytes, 0) == kBytes);
                Verify(std::memcmp(data.data(), input[index].data(), kBytes) == 0);
            });
        } else if (volume) {
            double elapsed          = static_cast<double>(Detail::Timestamp() - start);
            Detail::current_profile = nullptr;
            Verify(profile.commits_ == kWrites);
            std::printf(
                "commit %.2f%% main-sync %.2f%% content %.2f%% bytes %llu syncs "
                "%llu\n",
                100 * profile.commit_ / elapsed,
                100 * profile.sync_ / elapsed,
                100 * profile.content_ / elapsed,
                static_cast<unsigned long long>(profile.bytes_),
                static_cast<unsigned long long>(profile.syncs_));
        }
    }
    if (volume && !history) {
        /*
         * Keep all per-file revisions while varying only the durability boundary.
         */
        for (int group : {8, 32, 128}) {
            auto start = std::chrono::steady_clock::now();
            for (int base = 0; base < kWrites; base += group) {
                Verify(volume->Batch([&](Volume& batch) {
                    for (int i = base; i < base + group; ++i) {
                        int fd = batch.Open(name, O_WRONLY);
                        Verify(
                            fd >= 0 && batch.Write(fd, input[i].data(), kBytes) == kBytes &&
                            batch.Close(fd) == 0);
                    }
                    return 0;
                }) == 0);
            }
            auto seconds =
                std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
            std::printf("group %d file.write %.2f/s\n", group, kWrites / seconds);
        }
    }
}

}

/**
 * @brief Isolate the API profiles and clean up after all descriptors close.
 * @param argc Argument count.
 * @param argv Select history to measure one version per write with the current backend.
 * @return Zero on success.
 */
int main(int argc, char** argv) {
    const bool history = argc == 2 && std::strcmp(argv[1], "history") == 0;
    Verify(argc == 1 || history);
    auto base = std::filesystem::temp_directory_path() /
                ("strata-paths-" + std::to_string(std::random_device{}()));
    Verify(std::filesystem::create_directory(base));
    if (!history) {
        Run(base, nullptr, false);
        Run(base, nullptr, true);
    }
    {
        Volume  volume;
        Options options    = TestOptions();
        options.workspace_ = history;
        options.retention_ = 512;
        Verify(volume.Attach(base / "test", options) == 0);
        Run(base, &volume, true, history);
        Verify(volume.VerifyStorage() == 0 && volume.Shutdown() == 0);
        if (history) {
            Volume                reopened;
            std::vector<Snapshot> versions;
            Verify(
                reopened.Attach(base / "test", options) == 0 && reopened.Snapshots(versions) == 0);
            Verify(versions.size() == 3 * kWrites && reopened.VerifyStorage() == 0);
            Verify(reopened.Shutdown() == 0);
        }
    }
    std::filesystem::remove_all(base);
    return 0;
}
