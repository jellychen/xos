/**
 * @file resize.cc
 * @brief Isolate shrink, publication, forced reclamation and snapshot visibility.
 */

#include "backend.h"
#include "workspace-fixture.h"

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
using Bytes = std::vector<unsigned char>;
using Clock = std::chrono::steady_clock;

/**
 * @brief Match the 8 MiB input and 4 KiB steps of the external workspace probe.
 */
constexpr int kLength = 8 * 1024 * 1024;
constexpr int kStep   = 4096;

/**
 * @brief End a run if the shortened file, restored zero tail or saved version differs.
 * @param ok Expected result.
 * @param line Source location.
 */
void Check(bool ok, int line) {
    if (!ok) {
        std::fprintf(stderr, "Resize failed at line %d, errno %d\n", line, errno);
        std::exit(1);
    }
}

#define STRATA_VERIFY(expr) Check((expr), __LINE__)

/**
 * @brief Wait for a native durable boundary in the synchronized reference only.
 * @param fd Open native file descriptor.
 */
void Sync(int fd) {
#ifdef __APPLE__
    STRATA_VERIFY(fcntl(fd, F_FULLFSYNC) == 0);
#else
    STRATA_VERIFY(fsync(fd) == 0);
#endif
}

/**
 * @brief Express a contiguous timing interval in microseconds.
 * @param start Inclusive starting time.
 * @param finish Exclusive ending time.
 * @return Elapsed wall time.
 */
double Elapsed(Clock::time_point start, Clock::time_point finish) {
    return std::chrono::duration<double, std::micro>(finish - start).count();
}

/**
 * @brief Measure one fresh file, including the final commit and separately the collector.
 * @param path Scratch path, never reused while the volume is live.
 * @param mode Native, synchronous, immediate reclamation, grouped or snapshot mode.
 * @param name Workload identifier.
 * @param keep Final byte length after all steps.
 * @param steps Number of decreasing EOF requests.
 * @param input Original byte sequence also used to verify the retained prefix.
 * @param actual Reusable output buffer.
 */
void Sample(
    const std::filesystem::path& path,
    std::string_view             mode,
    const char*                  name,
    int                          keep,
    int                          steps,
    const Bytes&                 input,
    Bytes&                       actual) {
    const bool       native = mode == "native" || mode == "native-sync";
    const bool       sync   = mode == "native-sync" || mode == "journal";
    WorkspaceFixture session;
    Volume           volume;
    Options          options = TestOptions();
    options.unsafe_no_sync_  = !sync;
    if (!TestDefaults()) {
        options.writeback_interval_ms_ = 0;
        options.gc_interval_ms_        = 0;
    }
    if (mode == "eager") {
        options.reclaim_segments_ = 0;
        options.writeback_bytes_  = 0;
    }
    STRATA_VERIFY(native || session.Attach(volume, path, options, true));
    auto fd = native ? open(path.c_str(), O_CREAT | O_RDWR | O_EXCL, 0600)
                     : volume.Open("/data", O_CREAT | O_RDWR);
    STRATA_VERIFY(fd >= 0);
    for (int pos = 0; pos < kLength; pos += 65536) {
        auto src = input.data() + pos;
        STRATA_VERIFY(
            (native ? pwrite(fd, src, 65536, pos) : volume.Pwrite(fd, src, 65536, pos)) == 65536);
    }
    auto publish = [&] {
        if (!native) {
            STRATA_VERIFY(volume.Flush() == 0);
        } else if (sync) {
            Sync(fd);
        }
    };
    publish();
    std::int64_t snapshot = 0;
    if (mode == "snapshot") {
        STRATA_VERIFY(volume.CreateSnapshot(snapshot, "original") == 0);
    }

    /*
     * Keep the logical request, final transaction and explicit collection separate.
     * A forced Reclaim also vacuums free metadata pages, even without queued links.
     */
    Detail::Profile profile;
    Detail::current_profile = &profile;
    auto start              = Clock::now();
    for (int i = steps - 1; i >= 0; --i) {
        int size = keep + i * kStep;
        STRATA_VERIFY((native ? ftruncate(fd, size) : volume.Ftruncate(fd, size)) == 0);
    }
    auto submitted = Clock::now();
    publish();
    auto committed          = Clock::now();
    Detail::current_profile = nullptr;
    if (!native) {
        STRATA_VERIFY(volume.Reclaim() == 0);
    }
    auto collected = Clock::now();

    /*
     * Reopen the file descriptor, verify the retained prefix and EOF, then
     * extend and verify every newly visible byte.
     */
    if (!native) {
        STRATA_VERIFY(volume.Close(fd) == 0);
    }
    std::printf(
        "resize %s %s %d %.3f %.3f %.3f %.3f %llu %llu\n",
        mode.data(),
        name,
        steps,
        Elapsed(start, submitted),
        Elapsed(start, committed),
        Elapsed(committed, collected),
        Elapsed(start, collected),
        static_cast<unsigned long long>(profile.commits_),
        static_cast<unsigned long long>(profile.bytes_));
    if (native) {
        STRATA_VERIFY(pread(fd, actual.data(), actual.size(), 0) == keep);
        STRATA_VERIFY(std::equal(actual.begin(), actual.begin() + keep, input.begin()));
        STRATA_VERIFY(ftruncate(fd, kLength) == 0);
        STRATA_VERIFY(pread(fd, actual.data(), actual.size(), 0) == kLength);
        STRATA_VERIFY(close(fd) == 0);
    } else {
        auto reader = volume.Open("/data", O_RDWR);
        STRATA_VERIFY(reader >= 0 && volume.Pread(reader, actual.data(), actual.size(), 0) == keep);
        STRATA_VERIFY(std::equal(actual.begin(), actual.begin() + keep, input.begin()));
        STRATA_VERIFY(volume.Ftruncate(reader, kLength) == 0);
        STRATA_VERIFY(volume.Pread(reader, actual.data(), actual.size(), 0) == kLength);
        STRATA_VERIFY(volume.Close(reader) == 0);
    }
    STRATA_VERIFY(std::equal(actual.begin(), actual.begin() + keep, input.begin()));
    STRATA_VERIFY(
        std::all_of(actual.begin() + keep, actual.end(), [](auto byte) { return !byte; }));
    if (snapshot) {
        STRATA_VERIFY(
            volume.PreadVersion("/data", snapshot, actual.data(), actual.size(), 0) == kLength);
        STRATA_VERIFY(actual == input);
    }
    STRATA_VERIFY(native || session.Detach(volume));
}

}

/**
 * @brief Rotate the first profile and verify every sample outside its timed region.
 * @return Zero if all six profiles and five shrink scenarios pass.
 */
int main() {
    auto root = std::filesystem::temp_directory_path() /
                ("strata-resize-" + std::to_string(std::random_device{}()));
    STRATA_VERIFY(std::filesystem::create_directory(root));
    const auto    path = root / "volume";
    Bytes         input(kLength), actual(kLength);
    std::uint32_t state = 126;
    for (auto& byte : input) {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        byte = static_cast<unsigned char>(state);
    }

#ifdef STRATA_UNSAFE_BENCH
    std::array modes{"native", "grouped", "eager", "snapshot", "journal", "native-sync"};
#else
    std::array modes{"native", "journal", "native-sync"};
#endif
    for (int pass = 0; pass < 3; ++pass) {
        for (auto mode : modes) {
            auto run = [&](const char* name, int keep, int steps = 1) {
                Sample(path, mode, name, keep, steps, input, actual);
                if (!std::string_view(mode).starts_with("native")) {
                    WorkspaceFixture session;
                    Volume           reopened;
                    STRATA_VERIFY(
                        session.Attach(reopened, path, TestOptions(), false) &&
                        reopened.ReadFile("/data", actual) == 0);
                    STRATA_VERIFY(
                        actual.size() == kLength &&
                        std::equal(actual.begin(), actual.begin() + keep, input.begin()));
                    STRATA_VERIFY(std::all_of(actual.begin() + keep, actual.end(), [](auto byte) {
                        return !byte;
                    }));
                    STRATA_VERIFY(session.Detach(reopened));
                }
                STRATA_VERIFY(std::filesystem::remove(path));
            };
            run("shrink-4k", kLength - kStep);
            run("shrink-half", kLength / 2);
            run("shrink-unaligned", kLength / 2 + 123);
            run("shrink-128", kLength - kStep * 128, 128);
            run("zero", 0);
        }
        std::rotate(modes.begin(), modes.begin() + 1, modes.end());
    }
    STRATA_VERIFY(std::filesystem::remove_all(root) > 0);
    return 0;
}
