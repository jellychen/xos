/**
 * @file writeback.cc
 * @brief Compare direct and sorted positioned writes on a user-selected host disk.
 */

#include "backend.h"

#include "../../components/strata/fs/profile.h"
#include "../../components/strata/fs/volume.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <numeric>
#include <random>
#include <string_view>

#include <fcntl.h>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace {

using namespace XOS::Strata;

/**
 * @brief Fixed logical input and page working set. Include small and long bursts.
 */
constexpr std::size_t kFile  = 8 * 1024 * 1024;
constexpr std::size_t kWrite = 4096;

/**
 * @brief Discard measurements when an operation or content verification fails.
 * @param ok Required invariant.
 */
void Verify(bool ok) {
    if (!ok) {
        std::perror("writeback");
        std::abort();
    }
}

/**
 * @brief Time the same trace on a fresh host file and verify it after reopening.
 * @param file Private native path, on the same disk as the test volume.
 * @param base Initial file contents.
 * @param input Contiguous application writes.
 * @param offsets Identical positions for the native and volume runs.
 * @param sync Include a final host sync in the measurement.
 * @param submitted Elapsed seconds before the last host barrier.
 * @param actual Receives all bytes after closing and reopening the native file.
 * @return Elapsed seconds for the overwrite loop and optional barrier.
 */
double Native(
    const std::filesystem::path&      file,
    const std::vector<unsigned char>& base,
    const std::vector<unsigned char>& input,
    const std::vector<std::size_t>&   offsets,
    bool                              sync,
    double&                           submitted,
    std::vector<unsigned char>&       actual) {
    actual.resize(kFile);
#ifdef _WIN32
    auto fd = CreateFileW(
        file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    DWORD done = 0;
    Verify(
        fd != INVALID_HANDLE_VALUE && WriteFile(fd, base.data(), kFile, &done, nullptr) &&
        done == kFile);
    Verify(!sync || FlushFileBuffers(fd));
    auto start = std::chrono::steady_clock::now();
    for (std::size_t i = 0; i < offsets.size(); ++i) {
        OVERLAPPED at{};
        at.Offset = static_cast<DWORD>(offsets[i]);
        Verify(WriteFile(fd, input.data() + i * kWrite, kWrite, &done, &at) && done == kWrite);
    }
    submitted = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    Verify(!sync || FlushFileBuffers(fd));
    auto elapsed = std::chrono::steady_clock::now() - start;
    Verify(CloseHandle(fd));
    fd = CreateFileW(
        file.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    Verify(
        fd != INVALID_HANDLE_VALUE && ReadFile(fd, actual.data(), kFile, &done, nullptr) &&
        done == kFile);
    Verify(CloseHandle(fd));
#else
    int fd = open(file.c_str(), O_CREAT | O_EXCL | O_WRONLY, 0600);
    Verify(fd >= 0 && write(fd, base.data(), kFile) == kFile);
#ifdef __APPLE__
    const auto barrier = [&] { return fcntl(fd, F_FULLFSYNC); };
#else
    const auto barrier = [&] { return fsync(fd); };
#endif
    Verify(!sync || barrier() == 0);
    auto start = std::chrono::steady_clock::now();
    for (std::size_t i = 0; i < offsets.size(); ++i) {
        Verify(pwrite(fd, input.data() + i * kWrite, kWrite, offsets[i]) == kWrite);
    }
    submitted = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    Verify(!sync || barrier() == 0);
    auto elapsed = std::chrono::steady_clock::now() - start;
    Verify(close(fd) == 0);
    fd = open(file.c_str(), O_RDONLY);
    Verify(fd >= 0 && read(fd, actual.data(), kFile) == kFile && close(fd) == 0);
#endif
    return std::chrono::duration<double>(elapsed).count();
}

/**
 * @brief Run a deterministic overwrite trace and verify bytes after a clean reopen.
 * @param file Fresh volume on the selected disk.
 * @param count Number of 4 KiB writes.
 * @param buffer Maximum pending bytes, zero for direct writes, negative for a native file.
 * @param cached Keep an entire live file image for dense overwrites.
 * @param sync Include a host storage barrier in this run.
 * @param journal Keep recoverable commits and sync each write-back run.
 */
void Measure(
    const std::filesystem::path& file,
    std::size_t                  count,
    std::int64_t                 buffer,
    bool                         cached,
    bool                         sync,
    bool                         journal) {
    /*
     * Construct a noncompressible base and an independent expected result.
     * Generate inputs and offsets outside the measured interval for all modes.
     */
    std::mt19937               random(996);
    std::vector<unsigned char> expected(kFile), input(count * kWrite), actual;
    std::vector<std::size_t>   offsets(count);
    for (auto& byte : expected) {
        byte = static_cast<unsigned char>(random());
    }
    for (auto& byte : input) {
        byte = static_cast<unsigned char>(random());
    }
    for (auto& position : offsets) {
        position = (random() % (kFile / kWrite)) * kWrite;
    }
    Options options          = TestOptions();
    options.workspace_       = true;
    options.unsafe_no_sync_  = !journal;
    options.writeback_bytes_ = buffer;
    if (!cached) {
        options.cache_bytes_ = 0;
    }
    Detail::Profile profile;
    double          seconds   = 0;
    double          submitted = 0;
    if (buffer < 0) {
        seconds = Native(file, expected, input, offsets, sync, submitted, actual);
    } else {
        Volume volume;
        Verify(volume.Attach(file, options) == 0);
        auto fd = volume.Open("/data", O_CREAT | O_RDWR);
        Verify(fd >= 0 && volume.Write(fd, expected.data(), expected.size()) == kFile);

        Verify(volume.Flush() == 0 && (!sync || volume.Fsync(fd) == 0));

        /*
         * Include the final merge and pager commit in both modes.
         */
        Detail::current_profile = &profile;
        auto start              = std::chrono::steady_clock::now();
        for (std::size_t i = 0; i < count; ++i) {
            Verify(volume.Pwrite(fd, input.data() + i * kWrite, kWrite, offsets[i]) == kWrite);
        }
        submitted = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        Verify((sync && !journal ? volume.Fsync(fd) : volume.Flush()) == 0);
        seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        Detail::current_profile = nullptr;
        if (journal) {
            Verify(profile.commits_ > 0 && profile.syncs_ >= profile.commits_);
        } else {
            Verify(profile.syncs_ == static_cast<unsigned>(sync));
        }
        Verify(volume.Close(fd) == 0);
    }
    for (std::size_t i = 0; i < count; ++i) {
        std::memcpy(expected.data() + offsets[i], input.data() + i * kWrite, kWrite);
    }
    if (buffer >= 0) {
        Volume check;
        Verify(check.Attach(file, options) == 0);
        Verify(check.ReadFile("/data", actual) == 0);
    }
    Verify(actual == expected);
    std::printf(
        "writes %zu cache %d buffer %lld ops %.0f commits %llu calls %llu runs %llu bytes %llu "
        "sync %d journal %d shadowed %llu covered %llu\n",
        count,
        static_cast<int>(cached),
        static_cast<long long>(buffer),
        count / seconds,
        static_cast<unsigned long long>(profile.commits_),
        static_cast<unsigned long long>(profile.writes_),
        static_cast<unsigned long long>(profile.runs_),
        static_cast<unsigned long long>(profile.bytes_),
        static_cast<int>(sync),
        static_cast<int>(journal),
        static_cast<unsigned long long>(profile.shadowed_),
        static_cast<unsigned long long>(profile.covered_));

    /*
     * The first three times split the caller's wall clock. The last three counters
     * overlap those intervals and each other. A full buffer can commit inside Pwrite.
     */
    std::printf(
        "timing %zu %d %lld %.3f %.3f %.3f %.3f %.3f %.3f\n",
        count,
        static_cast<int>(cached),
        static_cast<long long>(buffer),
        submitted * 1e6,
        (seconds - submitted) * 1e6,
        seconds * 1e6,
        profile.commit_ / 1000.0,
        profile.sync_ / 1000.0,
        profile.content_ / 1000.0);

    std::error_code error;
    Verify(std::filesystem::remove(file, error));
}

#if !defined(STRATA_NO_METADATA) && !defined(STRATA_NO_HISTORY) && !defined(STRATA_NO_CACHE)
/**
 * @brief Measure a write burst larger than the cache on a fresh, versioned volume.
 * @param file Independent scratch path, removed after reopening and verification.
 * @param seed Stable seed for the input, edit order and overwrite bytes.
 */
void FlushTail(const std::filesystem::path& file, unsigned seed) {
    using Clock                     = std::chrono::steady_clock;
    constexpr std::size_t kFiles    = 4;
    constexpr std::size_t kLength   = 3 << 20;
    constexpr std::size_t kRequests = 1536;
    const auto            name      = [](std::size_t i) { return "/tail-" + std::to_string(i); };
    const auto            micros    = [](Clock::duration d) {
        return std::chrono::duration<double, std::micro>(d).count();
    };

    Options options{.metadata_backend_ = MetadataBackend::LOG, .log_wal_ = false};
    options.cache_bytes_           = 4 << 20;
    options.writeback_bytes_       = 4 << 20;
    options.gc_interval_ms_        = 0;
    options.writeback_interval_ms_ = 0;
    options.workspace_             = true;
    std::mt19937                                   random(seed);
    std::array<std::vector<unsigned char>, kFiles> base;
    std::vector<unsigned char>                     edits(kRequests * kWrite);
    std::vector<std::size_t>                       positions(kFiles * kLength / kWrite);
    std::iota(positions.begin(), positions.end(), 0);
    std::shuffle(positions.begin(), positions.end(), random);
    std::generate(edits.begin(), edits.end(), [&] { return random(); });

    /*
     * Reopen before the timed burst so previous writes leave no decoded
     * images. Use a permutation to prevent reclamation of repeated cells.
     */
    std::int64_t version = 0;
    Volume       initial;
    Verify(initial.Attach(file, options) == 0);
    for (std::size_t i = 0; i < kFiles; ++i) {
        base[i].resize(kLength);
        std::generate(base[i].begin(), base[i].end(), [&] { return random(); });
        const int fd = initial.Open(name(i), O_CREAT | O_RDWR);
        Verify(fd >= 0 && initial.Write(fd, base[i].data(), kLength) == kLength);
        Verify(initial.Close(fd) == 0);
    }
    Verify(initial.CreateSnapshot(version) == 0 && initial.Shutdown() == 0);
    auto expected = base;
    for (std::size_t n = 0; n < kRequests; ++n) {
        const auto pos = positions[n] * kWrite;
        std::memcpy(
            expected[pos / kLength].data() + pos % kLength, edits.data() + n * kWrite, kWrite);
    }

    Volume writer;
    Verify(writer.Attach(file, options) == 0);
    std::array<int, kFiles> files;
    for (std::size_t i = 0; i < files.size(); ++i) {
        files[i] = writer.Open(name(i), O_RDWR);
        Verify(files[i] >= 0);
    }
    std::vector<double> delays(kRequests);
    const auto          start = Clock::now();
    for (std::size_t n = 0; n < kRequests; ++n) {
        const auto pos   = positions[n] * kWrite;
        const auto begin = Clock::now();
        Verify(
            writer.Pwrite(files[pos / kLength], edits.data() + n * kWrite, kWrite, pos % kLength) ==
            kWrite);
        delays[n] = micros(Clock::now() - begin);
    }
    const auto sent = Clock::now();
    Verify(writer.Flush() == 0);
    const auto end = Clock::now();
    for (auto fd : files) {
        Verify(writer.Close(fd) == 0);
    }
    Verify(writer.Shutdown() == 0);

    /*
     * Keep restart, byte validation and file removal outside all timers.
     */
    Volume reader;
    Verify(reader.Attach(file, options) == 0 && reader.VerifyStorage() == 0);
    std::vector<unsigned char> actual;
    for (std::size_t i = 0; i < kFiles; ++i) {
        Verify(reader.ReadFile(name(i), actual) == 0 && actual == expected[i]);
        Verify(
            reader.PreadVersion(name(i), version, actual.data(), kLength, 0) == kLength &&
            actual == base[i]);
    }
    Verify(reader.Shutdown() == 0);
    std::error_code error;
    Verify(std::filesystem::remove(file, error));
    std::ranges::sort(delays);
    std::printf(
        "%u,%.3f,%.3f,%.3f,%.3f,%.3f,pass\n",
        seed,
        delays[delays.size() * 99 / 100],
        delays.back(),
        micros(sent - start),
        micros(end - sent),
        micros(end - start));
}
#endif

}

/**
 * @brief Compare three write budgets in rotated order on the same host filesystem.
 * @param argc Argument count.
 * @param argv Parent and mode, or parent, tail and a positive seed for one checked burst.
 * @return Zero after verifying all images and removing the private scratch directory.
 */
int main(int argc, char** argv) {
#if !defined(STRATA_NO_METADATA) && !defined(STRATA_NO_HISTORY) && !defined(STRATA_NO_CACHE)
    if (argc == 4 && std::string_view(argv[2]) == "tail") {
        const auto seed = std::atoi(argv[3]);
        Verify(seed > 0);
        const auto      root = std::filesystem::path(argv[1]) /
                               ("strata-tail-" + std::to_string(std::random_device{}()));
        std::error_code error;
        Verify(std::filesystem::create_directory(root, error));
        FlushTail(root / "volume", seed);
        Verify(std::filesystem::remove(root, error));
        return 0;
    }
#endif
    const std::string_view mode    = argc == 3 ? argv[2] : "journal";
    const bool             journal = mode == "journal";
    const bool             sync    = journal || mode == "sync";
    Verify(argc <= 3 && (sync || mode == "unsafe"));
#ifndef STRATA_UNSAFE_BENCH
    if (!journal) {
        std::fputs("This disposable mode requires --strata_unsafe_bench=y.\n", stderr);
        return 1;
    }
#endif
    std::error_code error;
    auto            parent =
        argc >= 2 ? std::filesystem::path(argv[1]) : std::filesystem::temp_directory_path(error);
    Verify(!error);
    auto root = parent / ("strata-writes-" + std::to_string(std::random_device{}()));
    Verify(std::filesystem::create_directory(root, error));
    std::array<std::int64_t, 3> limits{-1, 0, Options{}.writeback_bytes_};
    for (int round = 0; round < 3; ++round) {
        for (auto count : {128, 8192, 40960}) {
            for (auto cached : {false, true}) {
                for (auto limit : limits) {
                    /*
                     * The durable comparison syncs a native batch and each merged
                     * run. Exclude the unrelated one-sync-per-write policy.
                     */
                    if ((!cached || limit >= 0) && (!journal || limit != 0)) {
                        Measure(root / "volume", count, limit, cached, sync, journal);
                    }
                }
            }
        }
        std::rotate(limits.begin(), limits.begin() + 1, limits.end());
    }
    Verify(std::filesystem::remove(root, error));
    return 0;
}
