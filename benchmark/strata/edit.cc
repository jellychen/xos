/**
 * @file edit.cc
 * @brief Compare positioned edits including the configured commit boundary and verify after reopen.
 */

#include "backend.h"
#include "workspace-fixture.h"

#include "../../components/strata/fs/profile.h"
#include "../../components/strata/fs/volume.h"

#include <algorithm>
#include <vector>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>

#include <fcntl.h>
#include <unistd.h>

using namespace XOS::Strata;

namespace {

/**
 * @brief Native and Strata use exactly the input sequence in layerfs-vfs.rs.
 */
constexpr int kFile = 8 * 1024 * 1024;
constexpr int kPage = 65536;
using Clock         = std::chrono::steady_clock;
using Bytes         = std::vector<unsigned char>;

/**
 * @brief Discard a run on any failed write, sync, read, or verification.
 * @param valid Required success condition.
 */
void Verify(bool valid) {
    if (!valid) {
        std::perror("edit benchmark");
        std::abort();
    }
}

/**
 * @brief Rotate through native, hot image, and uncached edit configurations.
 * @param root Private temporary path for one trial.
 * @param mode Storage variant under test.
 * @param count Number of overwrites per group.
 */
void Run(const std::filesystem::path& root, const std::string& mode, int count) {
    /*
     * Keep the file size, seed, position generation and input bytes identical across variants.
     */
    const bool    native = mode == "native";
    const auto    path   = root / "container";
    std::uint32_t state  = 126;
    auto          random = [&] {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return state;
    };
    Options    options      = TestOptions();
    const bool ordinary     = mode == "ordinary";
    const bool buffered     = ordinary || mode == "buffered" || mode == "buffered-cold";
    options.workspace_      = mode == "workspace" || buffered;
    options.unsafe_no_sync_ = options.workspace_ && !ordinary;
    if (!buffered) {
        options.writeback_bytes_ = 0;
    }
    if (mode == "sparse" || mode == "unsorted" || mode == "buffered-cold") {
        options.cache_bytes_ = 0;
    }
    if (mode == "unsorted") {
        options.edit_bytes_ = 0;
    }
    if (mode == "uncombined") {
        options.flush_bytes_ = 0;
    }
    WorkspaceFixture session;
    Bytes            expected(kFile), actual(kFile);
    {
        Volume volume;
        Verify(native || session.Attach(volume, path, options, true));
        int fd = native ? open(path.c_str(), O_CREAT | O_RDWR, 0600)
                        : volume.Open("/edit", O_CREAT | O_RDWR);
        Verify(fd >= 0 && (native || volume.Flush() == 0));

        /*
         * Bootstrap the file sequentially then issue random block and byte overwrites.
         */
        for (int size : {kPage, 4096, 1}) {
            const bool       sequential = size == kPage;
            const int        requests   = sequential ? kFile / kPage : count;
            std::vector<int> offsets(requests);
            for (int i = 0; i < requests; ++i) {
                offsets[i] =
                    sequential ? i * size : static_cast<int>(random() % (kFile / size)) * size;
            }
            Bytes input(requests * size);
            for (auto& byte : input) {
                byte = random();
            }

            /*
             * Measure submission separately from the end-to-end commit. Count host
             * content xWrite calls, excluding the pager and journal.
             */
            Detail::Profile profile;
            double          staged = 0;
            auto            submit = [&](FileEdit* edit) {
                auto start = Clock::now();
                for (int i = 0; i < requests; ++i) {
                    auto* data = input.data() + i * size;
                    Verify(
                        (edit       ? edit->Pwrite(data, size, offsets[i])
                         : buffered ? volume.Pwrite(fd, data, size, offsets[i])
                                    : pwrite(fd, data, size, offsets[i])) == size);
                }
                staged = std::chrono::duration<double>(Clock::now() - start).count();
            };
            Detail::current_profile = &profile;
            auto start              = Clock::now();
            if (native) {
                submit(nullptr);
#ifdef __APPLE__
                Verify(fcntl(fd, F_FULLFSYNC) == 0);
#else
                Verify(fsync(fd) == 0);
#endif
            } else if (buffered) {
                submit(nullptr);
                Verify(volume.Flush() == 0);
                Verify(ordinary ? profile.syncs_ > 0 : profile.syncs_ == 0);
                Verify(ordinary ? profile.commits_ > 0 : profile.commits_ == 1);
            } else {
                Verify(volume.Edit(fd, [&](FileEdit& edit) {
                    submit(&edit);
                    return 0;
                }) == 0);
                Verify(
                    profile.commits_ == 1 &&
                    (options.workspace_ ? profile.syncs_ == 0 : profile.syncs_ > 0));
            }
            auto total              = std::chrono::duration<double>(Clock::now() - start).count();
            Detail::current_profile = nullptr;

            /*
             * Apply overlaps in the original order to an independent reference image.
             */
            for (int i = 0; i < requests; ++i) {
                std::memcpy(expected.data() + offsets[i], input.data() + i * size, size);
            }
            Verify(
                (native ? pread(fd, actual.data(), kFile, 0)
                        : volume.Pread(fd, actual.data(), kFile, 0)) == kFile &&
                actual == expected);
            auto units = sequential ? 8 : requests;
            std::printf(
                "edit %s %d %d %.3f %.3f %llu %llu\n",
                mode.c_str(),
                count,
                size,
                units / staged,
                units / total,
                static_cast<unsigned long long>(profile.writes_),
                static_cast<unsigned long long>(profile.bytes_));
        }
        Verify((native ? close(fd) : volume.Close(fd)) == 0);
        Verify(native || session.Detach(volume));
    }

    /*
     * The last comparison must bypass all buffers and verify the stored payloads.
     */
    if (!native) {
        Volume check;
        Verify(
            session.Attach(check, path, options, false) && check.ReadFile("/edit", actual) == 0 &&
            actual == expected);
        Verify(session.Detach(check));
    } else {
        int fd = open(path.c_str(), O_RDONLY);
        Verify(
            fd >= 0 && read(fd, actual.data(), kFile) == kFile && actual == expected &&
            close(fd) == 0);
    }
}

}

/**
 * @brief Collect three fresh runs with rotated mode order.
 * @param argc Argument count.
 * @param argv Use compare to pair native calls with ordinary synchronized volume writes.
 * @return Zero after all comparisons pass.
 */
int main(int argc, char** argv) {
    const bool compare = argc == 2 && std::strcmp(argv[1], "compare") == 0;
    Verify(argc == 1 || compare);

    /*
     * Limit the scratch volume lifetime to a single measurement.
     */
#ifdef STRATA_UNSAFE_BENCH
    std::vector<std::string> modes = {
        "native",
        "hot",
        "sparse",
        "uncombined",
        "unsorted",
        "workspace",
        "buffered",
        "buffered-cold"};
#else
    std::vector<std::string> modes = {"native", "hot", "sparse", "uncombined", "unsorted"};
#endif
    if (compare) {
        modes = {"native", "ordinary"};
    }
    std::puts("edit mode group bytes staged/s committed/s content_writes payload_bytes");
    for (int pass = 0; pass < 3; ++pass) {
        for (int count : {128, 8192}) {
            for (const auto& mode : modes) {
                auto dir = std::filesystem::temp_directory_path() /
                           ("strata-edit-" + std::to_string(std::random_device{}()));
                Verify(std::filesystem::create_directory(dir));
                Run(dir, mode, count);
                std::filesystem::remove_all(dir);
            }
        }
        std::rotate(modes.begin(), modes.begin() + (compare ? 1 : 2), modes.end());
    }
    return 0;
}
