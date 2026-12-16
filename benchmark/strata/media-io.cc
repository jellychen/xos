/**
 * @file media-io.cc
 * @brief Replay an identical checked media trace on Strata and the native host.
 */

#include "workspace-fixture.h"

#include <components/strata/fs/io-cost.h>
#include <components/strata/fs/profile.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <vector>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {

using namespace XOS::Strata;
using Path  = std::filesystem::path;
using Bytes = std::vector<unsigned char>;
using Clock = std::chrono::steady_clock;

constexpr std::size_t kPage  = 4096;
constexpr std::size_t kChunk = 65536;

/**
 * @brief Fail the whole trial on a missed byte or an incomplete I/O.
 * @param valid Expected invariant.
 * @param line Source line.
 */
void Check(bool valid, int line) {
    if (!valid) {
        std::fprintf(stderr, "media-io line %d errno %d\n", line, errno);
        std::exit(1);
    }
}

#define IO_CHECK(expr) Check((expr), __LINE__)

/**
 * @brief Read a reference outside the timed region, including partial final chunks.
 * @param file Original staged media.
 * @return Complete input.
 */
Bytes Load(const Path& file) {
    std::error_code error;
    const auto      size = std::filesystem::file_size(file, error);
    IO_CHECK(!error && size > 0);
    Bytes data(size);
    auto* input = std::fopen(file.c_str(), "rb");
    IO_CHECK(input && std::fread(data.data(), 1, size, input) == size && !std::fclose(input));
    return data;
}

/**
 * @brief Precomputed full-block media edit with a separate immutable donor.
 */
struct Request {
    /**
     * @brief File number and byte position in the file.
     */
    std::size_t id_ = 0, offset_ = 0;

    /**
     * @brief File number and byte position of the replacement from the original corpus.
     */
    std::size_t donor_ = 0, source_ = 0;
};

#ifdef STRATA_IO_COSTS
/**
 * @brief Report one exclusive stage breakdown outside the timing window.
 * @param phase Operation name in the ordinary benchmark output.
 * @param part Either the loop itself or the following barrier.
 * @param elapsed Complete interval including harness overhead and validation.
 * @param costs Non-overlapping stage durations and invocation counts.
 * @param profile Independent logical traffic counters, never added to stage durations.
 */
void ReportCosts(
    const char*            phase,
    const char*            part,
    Clock::duration        elapsed,
    const Detail::IoCosts& costs,
    const Detail::Profile& profile) {
    const auto total = std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count();
    std::fprintf(stderr, "%s,%s,%lld", phase, part, static_cast<long long>(total));
    for (std::size_t i = 0; i < costs.ns_.size(); ++i) {
        std::fprintf(
            stderr,
            ",%llu,%llu",
            static_cast<unsigned long long>(costs.ns_[i]),
            static_cast<unsigned long long>(costs.calls_[i]));
    }
    for (const auto value :
         {profile.read_bytes_,
          profile.bytes_,
          profile.index_read_bytes_,
          profile.index_write_bytes_,
          profile.slice_hits_,
          profile.read_groups_,
          profile.syncs_,
          profile.merge_,
          profile.merge_pages_}) {
        std::fprintf(stderr, ",%llu", static_cast<unsigned long long>(value));
    }
    std::fputc('\n', stderr);
}
#endif

/**
 * @brief Time complete operations separately from the final synchronization.
 * @param phase Stable CSV phase identifier.
 * @param count Operations to issue.
 * @param bytes Total transferred bytes including every short file tail.
 * @param run Executes and verifies one operation.
 * @param finish Optional synchronization after all operations.
 */
template <typename Run, typename Finish>
void Measure(
    const char*   phase,
    std::size_t   count,
    std::size_t   bytes,
    const Run&    run,
    const Finish& finish) {
    std::vector<double> times(count);
    Detail::Profile     traffic;
    if (std::getenv("MEDIA_READ_PROFILE")) {
        Detail::current_profile = &traffic;
    }
#ifdef STRATA_IO_COSTS
    /*
     * Install separate thread-local counters around the foreground loop and
     * its barrier. Background worker time never contributes to these totals.
     */
    Detail::IoCosts front, wait;
    Detail::Profile barrier;
    const bool      measure = std::getenv("MEDIA_COSTS") != nullptr;
    if (measure) {
        Detail::IoCosts::current_ = &front;
        Detail::current_profile   = &traffic;
    }
#endif
    const auto begin = Clock::now();
    for (std::size_t i = 0; i < count; ++i) {
        const auto stamp = Clock::now();
        run(i);
        times[i] = std::chrono::duration<double, std::micro>(Clock::now() - stamp).count();
    }
    const auto sent         = Clock::now();
    Detail::current_profile = nullptr;
#ifdef STRATA_IO_COSTS
    if (measure) {
        Detail::IoCosts::current_ = &wait;
        Detail::current_profile   = &barrier;
    }
#endif
    finish();
    const auto done = Clock::now();
#ifdef STRATA_IO_COSTS
    if (measure) {
        Detail::IoCosts::current_ = nullptr;
        Detail::current_profile   = nullptr;
        ReportCosts(phase, "front", sent - begin, front, traffic);
        ReportCosts(phase, "barrier", done - sent, wait, barrier);
    }
#endif
    if (std::getenv("MEDIA_READ_PROFILE")) {
        std::fprintf(
            stderr,
            "%s,%llu,%llu,%llu,%llu,%llu\n",
            phase,
            static_cast<unsigned long long>(traffic.reads_),
            static_cast<unsigned long long>(traffic.read_bytes_),
            static_cast<unsigned long long>(traffic.slice_hits_),
            static_cast<unsigned long long>(traffic.read_groups_),
            static_cast<unsigned long long>(traffic.index_read_bytes_));
    }
    std::ranges::sort(times);
    std::printf(
        "%s,%zu,%zu,%.9f,%.9f,%.3f,%.3f,%.3f\n",
        phase,
        count,
        bytes,
        std::chrono::duration<double>(sent - begin).count(),
        std::chrono::duration<double>(done - sent).count(),
        times[count / 2],
        times[count * 99 / 100],
        times.back());
    std::fflush(stdout);
}

}

/**
 * @brief Separate file creation, sequential transfers and 4 KiB seeks.
 * @param argc Program plus four required parameters and an optional Strata diagnostic setting.
 * @param argv Backend, input directory, trace, fresh store and optional setting.
 * @return Zero only after the closed state and retained originals match.
 */
int main(int argc, char** argv) {
    IO_CHECK(argc == 5 || argc == 6);
    const bool native = std::string_view(argv[1]) == "native";
    IO_CHECK(native || std::string_view(argv[1]) == "strata");
    const bool diagnostic = argc == 6;
    Options    options;
    if (diagnostic) {
        IO_CHECK(!native && std::getenv("MEDIA_REVISIT"));
        const std::string_view setting(argv[5]);
        if (setting == "no-compression") {
            options.compression_ = 0;
        } else if (setting == "page16") {
            options.page_size_ = 16 << 10;
        } else if (setting == "page32") {
            options.page_size_ = 32 << 10;
        } else if (setting == "no-cache") {
            options.cache_bytes_ = 0;
        } else {
            IO_CHECK(setting == "default");
        }
    }
    /*
     * These one-factor controls use the full trace including mutations
     * and the post-reopen verification of both versions.
     */
    auto pageBudget = Options::default_metadata_cache_bytes_;
    if (const auto* control = std::getenv("MEDIA_CONTROL")) {
        IO_CHECK(!native && !diagnostic && std::getenv("STRATA_TEST_WORKSPACES"));
        if (std::string_view(control) == "plain") {
            options.compression_ = 0;
        } else if (std::string_view(control) == "spill512") {
            options.spill_wal_bytes_ = 512LL << 20;
        } else if (std::string_view(control) == "whole") {
            options.seekable_compression_ = false;
        } else if (std::string_view(control) == "serial") {
            options.parallel_frames_ = false;
        } else if (std::string_view(control) == "histogram") {
            options.prefix_probe_ = false;
        } else if (std::string_view(control) == "legacy") {
            options.prefix_probe_    = false;
            options.parallel_frames_ = false;
        } else {
            IO_CHECK(std::string_view(control) == "index1");
            pageBudget = 1 << 20;
        }
    }
    const Path    source = argv[2], root = argv[4];
    std::ifstream trace(argv[3]);
    std::size_t   count = 0, operations = 0;
    IO_CHECK(trace >> count >> operations && count && operations && operations <= SIZE_MAX / kPage);
    std::vector<std::string> names(count);
    std::vector<Bytes>       data(count);
    std::size_t              total = 0;
    for (std::size_t i = 0; i < count; ++i) {
        IO_CHECK(
            trace >> names[i] && names[i].starts_with('m') &&
            names[i].find('/') == std::string::npos);
        data[i] = Load(source / names[i]);
        total += data[i].size();
    }
    std::vector<Request> requests(operations);
    Bytes                patches(operations * kPage), scratch(kChunk);
    for (std::size_t i = 0; i < operations; ++i) {
        auto& r = requests[i];
        IO_CHECK(
            trace >> r.id_ >> r.offset_ >> r.donor_ >> r.source_ && r.id_ < count &&
            r.donor_ < count);
        IO_CHECK(r.offset_ <= data[r.id_].size() && kPage <= data[r.id_].size() - r.offset_);
        IO_CHECK(r.source_ <= data[r.donor_].size() && kPage <= data[r.donor_].size() - r.source_);
        std::memcpy(patches.data() + i * kPage, data[r.donor_].data() + r.source_, kPage);
    }

    WorkspaceFixture fixture;
    Volume           volume;
    std::error_code  error;
    IO_CHECK(
        native ? std::filesystem::create_directory(root, error) && !error
               : fixture.Attach(volume, root, options, true, pageBudget));
    std::vector<int>           files(count);
    std::vector<unsigned char> dirty(count);
    const auto                 barrier = [&] {
        if (native) {
            for (std::size_t i = 0; i < count; ++i) {
                if (dirty[i]) {
                    IO_CHECK(!::fsync(files[i]));
                    dirty[i] = 0;
                }
            }
        } else {
            IO_CHECK(!volume.Flush());
        }
    };
    const auto put =
        [&](std::size_t id, std::size_t offset, const unsigned char* bytes, std::size_t size) {
            const auto n = native ? ::pwrite(files[id], bytes, size, offset)
                                  : volume.Pwrite(files[id], bytes, size, offset);
            IO_CHECK(n == static_cast<std::int64_t>(size));
            dirty[id] = 1;
        };
    const auto get = [&](std::size_t id, std::size_t offset, std::size_t size) {
        const auto n = native ? ::pread(files[id], scratch.data(), size, offset)
                              : volume.Pread(files[id], scratch.data(), size, offset);
        IO_CHECK(n == static_cast<std::int64_t>(size));
        STRATA_IO_STAGE(VERIFY);
        IO_CHECK(!std::memcmp(scratch.data(), data[id].data() + offset, size));
    };
    const auto scan = [&](std::size_t id) {
        for (std::size_t pos = 0; pos < data[id].size(); pos += kChunk) {
            get(id, pos, std::min(kChunk, data[id].size() - pos));
        }
    };
    const auto    seek = [&](std::size_t i) { get(requests[i].id_, requests[i].offset_, kPage); };
    const auto    noBarrier = [] {};
    constexpr int kFlags    = O_CREAT | O_EXCL | O_RDWR;
    Measure(
        "create",
        count,
        0,
        [&](std::size_t i) {
            files[i] = native ? ::open((root / names[i]).c_str(), kFlags, 0600)
                              : volume.Open("/" + names[i], kFlags);
            IO_CHECK(files[i] >= 0);
            dirty[i] = 1;
        },
        barrier);
    Measure(
        "seq-write",
        count,
        total,
        [&](std::size_t i) {
            for (std::size_t pos = 0; pos < data[i].size(); pos += kChunk) {
                put(i, pos, data[i].data() + pos, std::min(kChunk, data[i].size() - pos));
            }
        },
        barrier);
    if (std::getenv("MEDIA_REVISIT")) {
        Measure("random-first", operations, operations * kPage, seek, noBarrier);
        Measure("random-repeat", operations, operations * kPage, seek, noBarrier);
    }
    if (diagnostic) {
        /*
         * A separate volume starts with empty Strata caches. The host's
         * own page cache remains live. Keep reopen outside all read timers.
         */
        for (auto fd : files) {
            IO_CHECK(!volume.Close(fd));
        }
        IO_CHECK(fixture.Detach(volume));
        struct stat usage{};
        IO_CHECK(!::stat(root.c_str(), &usage) && usage.st_blocks > 0);
        std::fprintf(
            stderr, "allocated,%llu\n", static_cast<unsigned long long>(usage.st_blocks) * 512);
        Volume session;
        IO_CHECK(fixture.Attach(session, root, options, false));
        for (std::size_t i = 0; i < count; ++i) {
            files[i] = session.Open("/" + names[i], O_RDONLY);
            IO_CHECK(files[i] >= 0);
        }
        const auto probe = [&](std::size_t i) {
            const auto& r = requests[i];
            IO_CHECK(session.Pread(files[r.id_], scratch.data(), kPage, r.offset_) == kPage);
            IO_CHECK(!std::memcmp(scratch.data(), data[r.id_].data() + r.offset_, kPage));
        };
        Measure("reopen-first", operations, operations * kPage, probe, noBarrier);
        Measure("reopen-repeat", operations, operations * kPage, probe, noBarrier);
        Measure(
            "reopen-scan",
            count,
            total,
            [&](std::size_t i) {
                const auto& expected = data[i];
                for (std::size_t pos = 0; pos < expected.size(); pos += kChunk) {
                    const auto n = std::min(kChunk, expected.size() - pos);
                    IO_CHECK(
                        session.Pread(files[i], scratch.data(), kChunk, pos) ==
                        static_cast<std::int64_t>(n));
                    IO_CHECK(!std::memcmp(scratch.data(), expected.data() + pos, n));
                }
            },
            noBarrier);
        for (std::size_t i = 0; i < count; ++i) {
            IO_CHECK(session.Pread(files[i], scratch.data(), 1, data[i].size()) == 0);
            IO_CHECK(!session.Close(files[i]));
        }
        IO_CHECK(fixture.Detach(session));
        std::printf("verified,%zu,%zu\n", count, total);
        return 0;
    }
    Measure("seq-read", count, total, scan, noBarrier);
    Measure("random-read", operations, operations * kPage, seek, noBarrier);
    std::int64_t base = 0;
    IO_CHECK(native || (volume.CreateSnapshot(base) == 0 && base > 0));
    Measure(
        "random-write",
        operations,
        operations * kPage,
        [&](std::size_t i) {
            put(requests[i].id_, requests[i].offset_, patches.data() + i * kPage, kPage);
        },
        barrier);
    for (std::size_t i = 0; i < operations; ++i) {
        const auto& r = requests[i];
        std::memcpy(data[r.id_].data() + r.offset_, patches.data() + i * kPage, kPage);
    }
    Measure("random-after", operations, operations * kPage, seek, noBarrier);
    Measure("scan-after", count, total, scan, noBarrier);
    for (const auto fd : files) {
        IO_CHECK(!(native ? ::close(fd) : volume.Close(fd)));
    }
    std::int64_t next = 0;
    Volume       reopened;
    IO_CHECK(
        native ||
        (volume.CreateSnapshot(next) == 0 && next > base && !volume.Flush() &&
         fixture.Detach(volume) && fixture.Attach(reopened, root, options, false, pageBudget)));
    Bytes check(kChunk);
    for (std::size_t i = 0; i < count; ++i) {
        if (native) {
            IO_CHECK(Load(root / names[i]) == data[i]);
            continue;
        }
        const auto path = "/" + names[i];
        /*
         * A full-version read has an explicit 128 MiB default guard.
         * Check video files of any size in bounded ranges, including EOF.
         */
        const int fd       = reopened.Open(path, O_RDONLY);
        auto*     original = std::fopen((source / names[i]).c_str(), "rb");
        IO_CHECK(fd >= 0 && original);
        for (std::size_t pos = 0; pos < data[i].size(); pos += kChunk) {
            const auto n      = std::min(kChunk, data[i].size() - pos);
            const auto length = static_cast<std::int64_t>(n);
            IO_CHECK(reopened.Pread(fd, check.data(), kChunk, pos) == length);
            IO_CHECK(!std::memcmp(check.data(), data[i].data() + pos, n));
            IO_CHECK(reopened.PreadVersion(path, next, check.data(), kChunk, pos) == length);
            IO_CHECK(!std::memcmp(check.data(), data[i].data() + pos, n));
            IO_CHECK(std::fread(scratch.data(), 1, n, original) == n);
            IO_CHECK(reopened.PreadVersion(path, base, check.data(), kChunk, pos) == length);
            IO_CHECK(!std::memcmp(check.data(), scratch.data(), n));
        }
        const auto end = data[i].size();
        IO_CHECK(reopened.Pread(fd, check.data(), 1, end) == 0);
        IO_CHECK(reopened.PreadVersion(path, next, check.data(), 1, end) == 0);
        IO_CHECK(reopened.PreadVersion(path, base, check.data(), 1, end) == 0);
        IO_CHECK(std::fgetc(original) == EOF && std::feof(original) && !std::ferror(original));
        IO_CHECK(!std::fclose(original) && !reopened.Close(fd));
    }
    IO_CHECK(native || fixture.Detach(reopened));
    std::printf("verified,%zu,%zu\n", count, total);
}
