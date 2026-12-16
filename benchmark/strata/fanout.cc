/**
 * @file fanout.cc
 * @brief Separate namespace size, active set size and locality for verified random I/O.
 */

#include "workspace-fixture.h"

#include "../../components/strata/fs/frame-pool.h"
#include "../../components/strata/fs/profile.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <numeric>
#include <random>
#include <thread>

#include <fcntl.h>

namespace {

using namespace XOS::Strata;
using Clock = std::chrono::steady_clock;
using Block = std::array<std::uint64_t, 512>;
using Path  = std::filesystem::path;

constexpr int kGroup = 1000;

/**
 * @brief Stop before publishing timings on a failed invariant.
 * @param ok Result of the check.
 * @param line Source location of the operation.
 */
void Check(bool ok, int line) {
    if (!ok) {
        std::fprintf(stderr, "fanout failure line %d errno %d\n", line, errno);
        std::exit(1);
    }
}

#define FANOUT_CHECK(expr) Check((expr), __LINE__)

/**
 * @brief Produce a fixed-width, directory-partitioned absolute path.
 * @param id Zero-based file number.
 * @return Path within the disposable workspace.
 */
std::string Name(int id) {
    char path[48];
    std::snprintf(path, sizeof(path), "/d%05d/f%03d", id / kGroup, id % kGroup);
    return path;
}

/**
 * @brief Generate a distinct 4 KiB record, optionally using high-entropy data throughout.
 * @param id Zero-based file number.
 * @param revision Zero for the original bytes, otherwise the ordinal of the last edit.
 * @return Expected file image independent of engine state.
 */
Block Image(int id, unsigned revision) {
    Block         bytes;
    std::uint64_t value =
        (static_cast<std::uint64_t>(revision) << 32) | static_cast<unsigned>(id + 1);
    static const bool entropy = std::getenv("STRATA_TEST_ENTROPY") != nullptr;
    const auto        width   = entropy ? bytes.size() : 16;
    for (std::size_t i = 0; i < width; ++i) {
        bytes[i] = value;
        value ^= value << 13;
        value ^= value >> 7;
        value ^= value << 17;
    }
    for (std::size_t i = width; i < bytes.size(); i *= 2) {
        std::memcpy(bytes.data() + i, bytes.data(), i * sizeof(value));
    }
    return bytes;
}

/**
 * @brief Build a reusable volume in a new private directory. Never reuse a user's file.
 * @param root Directory that must not already exist.
 * @param count Number of populated 4 KiB files.
 */
void Seed(const Path& root, int count) {
    FANOUT_CHECK(std::filesystem::create_directory(root));
    WorkspaceFixture fixture;
    Volume           volume;
    const auto       path = root / "volume";
    FANOUT_CHECK(fixture.Attach(volume, path, Options{}, true));
    const auto start = Clock::now();
    for (int base = 0; base < count; base += kGroup) {
        FANOUT_CHECK(volume.Batch([&](Volume& batch) {
            FANOUT_CHECK(batch.Mkdir(Name(base).substr(0, 7)) == 0);
            for (int id = base; id < std::min(base + kGroup, count); ++id) {
                int        fd    = batch.Open(Name(id), O_CREAT | O_EXCL | O_RDWR);
                const auto bytes = Image(id, 0);
                FANOUT_CHECK(
                    fd >= 0 && batch.Pwrite(fd, bytes.data(), sizeof(bytes), 0) == sizeof(bytes));
                FANOUT_CHECK(batch.Close(fd) == 0);
            }
            return 0;
        }) == 0);
        if ((base + kGroup) % 50000 == 0 || base + kGroup >= count || !base) {
            std::printf(
                "seed %d %.3f %llu\n",
                std::min(base + kGroup, count),
                std::chrono::duration<double>(Clock::now() - start).count(),
                static_cast<unsigned long long>(std::filesystem::file_size(path)));
            std::fflush(stdout);
            FANOUT_CHECK(std::filesystem::space(root).available > (4ULL << 30));
        }
    }
    std::int64_t revision = 0;
    FANOUT_CHECK(volume.CreateSnapshot(revision) == 0 && revision > 0);
    FANOUT_CHECK(volume.Flush() == 0 && fixture.Detach(volume));
    std::printf("snapshot %lld\n", static_cast<long long>(revision));
}

/**
 * @brief Measure foreground service and the final durability barrier separately.
 * @param volume Open test copy.
 * @param phase Operation label.
 * @param count Number of operations to time.
 * @param action One checked operation with a zero-based ordinal.
 */
template <class Action>
void Measure(Volume& volume, const char* phase, int count, const Action& action) {
    std::vector<double> latency(count);
    Detail::Profile     profile;
    Detail::current_profile = &profile;
    const auto begin        = Clock::now();
    for (int i = 0; i < count; ++i) {
        const auto start = Clock::now();
        action(i);
        latency[i] = std::chrono::duration<double, std::micro>(Clock::now() - start).count();
    }
    /*
     * Keep the final barrier separate from counters captured on the caller's
     * thread. Background work is visible only in elapsed time and lock waits.
     */
    const auto      submitted = Clock::now();
    Detail::Profile barrier;
    Detail::current_profile = &barrier;
    FANOUT_CHECK(volume.Flush() == 0);
    const auto finish       = Clock::now();
    Detail::current_profile = nullptr;
    const auto front        = std::chrono::duration<double>(submitted - begin).count();
    const auto total        = std::chrono::duration<double>(finish - begin).count();
    std::ranges::sort(latency);
    std::printf(
        "%s,%d,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%llu,%llu,%.3f,%.3f,%.3f,%llu,%llu,"
        "%llu,%llu,%llu,%.3f,%.3f,%llu,%.3f,%.3f,%.3f,%.3f,%llu,%llu\n",
        phase,
        count,
        count / front,
        count / total,
        (total - front) * 1000,
        latency[count / 2],
        latency[count * 99 / 100],
        latency.back(),
        static_cast<unsigned long long>(profile.index_read_bytes_),
        static_cast<unsigned long long>(profile.reads_),
        profile.index_read_ / 1e6,
        profile.merge_ / 1e6,
        profile.sync_ / 1e6,
        static_cast<unsigned long long>(profile.syncs_),
        static_cast<unsigned long long>(profile.private_commits_),
        static_cast<unsigned long long>(profile.batches_),
        static_cast<unsigned long long>(profile.batch_files_),
        static_cast<unsigned long long>(profile.peak_batch_),
        profile.materialize_ / 1e6,
        profile.finish_ / 1e6,
        static_cast<unsigned long long>(barrier.batch_files_),
        barrier.materialize_ / 1e6,
        barrier.finish_ / 1e6,
        barrier.merge_ / 1e6,
        barrier.sync_ / 1e6,
        static_cast<unsigned long long>(profile.index_write_bytes_),
        static_cast<unsigned long long>(barrier.index_write_bytes_));
    std::fflush(stdout);
}

/**
 * @brief Generate one schedule for both the native engine and the external VFS probe.
 * @param ids All eligible file numbers, shuffled in place.
 * @param requests First random stream of active descriptor indices.
 * @param peers Independent peers for the second half of a mixed operation.
 * @param active Number of descriptors opened from the shuffled prefix.
 * @param seed Reproducible permutation seed.
 */
void Schedule(
    std::vector<int>& ids,
    std::vector<int>& requests,
    std::vector<int>& peers,
    int               active,
    unsigned          seed) {
    std::mt19937 permutation(seed), random(seed + 1);
    std::iota(ids.begin(), ids.end(), 0);
    std::shuffle(ids.begin(), ids.end(), permutation);
    for (std::size_t i = 0; i < requests.size(); ++i) {
        requests[i] = static_cast<int>(random() % active);
        peers[i]    = static_cast<int>(random() % active);
    }
}

/**
 * @brief Sample distinct paths, then randomize file and peer selection independently.
 * @param path Copy private to this trial.
 * @param span Number of file names eligible for sampling.
 * @param active Number of distinct open files.
 * @param count Number of requests per steady-state phase.
 * @param seed Reproducible access sequence.
 */
void Exercise(const Path& path, int span, int active, int count, unsigned seed) {
    WorkspaceFixture         fixture;
    Volume                   volume;
    std::vector<int>         ids(span), handles(active), requests(count), peers(count);
    std::vector<unsigned>    edits(active);
    std::vector<std::string> names(active);
    Schedule(ids, requests, peers, active, seed);
    for (int i = 0; i < active; ++i) {
        names[i] = Name(ids[i]);
    }
    Options options;
    if (const auto* slice = std::getenv("STRATA_FANOUT_SLICE")) {
        options.writeback_slice_files_ = std::atoi(slice);
    }
    if (const auto* limit = std::getenv("STRATA_FANOUT_FILES")) {
        options.writeback_files_ = std::atoi(limit);
    }
    FANOUT_CHECK(fixture.Attach(volume, path, options, false));
    std::vector<Snapshot> history;
    FANOUT_CHECK(volume.Snapshots(history) == 0 && history.size() == 1);
    const auto original = history.front().version_;
    std::puts(
        "phase,ops,front_s,full_s,flush_ms,p50_us,p99_us,max_us,index_read_bytes,content_reads,"
        "index_read_ms,merge_ms,sync_ms,early_syncs,private_commits,batches,batch_files,"
        "peak_batch,materialize_ms,finish_ms,flush_files,flush_materialize_ms,flush_finish_ms,"
        "flush_merge_ms,flush_sync_ms,index_write_bytes,flush_index_write_bytes");
    Measure(volume, "open", active, [&](int i) {
        handles[i] = volume.Open(names[i], O_RDWR);
        FANOUT_CHECK(handles[i] >= 0);
    });
    auto read = [&](int index, int fd) {
        Block bytes;
        FANOUT_CHECK(volume.Pread(fd, bytes.data(), sizeof(bytes), 0) == sizeof(bytes));
        FANOUT_CHECK(bytes == Image(ids[index], edits[index]));
    };
    auto write = [&](int index, unsigned ordinal) {
        const auto data = Image(ids[index], ordinal);
        FANOUT_CHECK(volume.Pwrite(handles[index], data.data(), sizeof(data), 0) == sizeof(data));
        edits[index] = ordinal;
    };
    Measure(volume, "first-read", active, [&](int i) { read(i, handles[i]); });
    Measure(volume, "random-read", count, [&](int i) {
        int index = requests[i];
        read(index, handles[index]);
    });
    Measure(volume, "open-read-close", count, [&](int i) {
        int       index = peers[i];
        const int fd    = volume.Open(names[index], O_RDONLY);
        FANOUT_CHECK(fd >= 0);
        read(index, fd);
        FANOUT_CHECK(volume.Close(fd) == 0);
    });
    Measure(volume, "random-write", count, [&](int i) { write(requests[i], i + 1); });
    Measure(volume, "mixed", count, [&](int i) {
        write(peers[i], count + i + 1);
        read(requests[i], handles[requests[i]]);
    });
    for (int fd : handles) {
        FANOUT_CHECK(volume.Close(fd) == 0);
    }
    std::int64_t updated = 0;
    FANOUT_CHECK(volume.CreateSnapshot(updated) == 0 && updated > original);
    FANOUT_CHECK(fixture.Detach(volume));

    /*
     * Read both retained versions and the current view from a fresh connection.
     * Reorder validation by physical name only after all measurements are over.
     */
    Volume check;
    FANOUT_CHECK(fixture.Attach(check, path, Options{}, false));
    std::vector<int> order(active);
    std::iota(order.begin(), order.end(), 0);
    std::ranges::sort(order, {}, [&](int i) { return ids[i]; });
    std::vector<unsigned char> bytes;
    const auto                 matches = [&](const Block& data) {
        return bytes.size() == sizeof(data) &&
               !std::memcmp(bytes.data(), data.data(), sizeof(data));
    };
    for (int i : order) {
        const auto expected = Image(ids[i], edits[i]);
        FANOUT_CHECK(check.ReadFile(names[i], bytes) == 0 && matches(expected));
        FANOUT_CHECK(check.ReadFileVersion(names[i], updated, bytes) == 0 && matches(expected));
        FANOUT_CHECK(
            check.ReadFileVersion(names[i], original, bytes) == 0 && matches(Image(ids[i], 0)));
    }
    FANOUT_CHECK(fixture.Detach(check));
    std::fprintf(
        stderr,
        "verified %d files, %llu bytes, seed %u\n",
        active,
        static_cast<unsigned long long>(active) * 3 * sizeof(Block),
        seed);
}

/**
 * @brief Reuse the same grant without authorizing a ticket from its previous lifetime.
 */
void VerifyFrames() {
    Detail::FramePool frames;
    Detail::Bytes     bytes(16384, 17);
    std::int64_t      charged = 0;
    FANOUT_CHECK(!frames.Add(bytes, 0, charged) && !charged);
    const auto first = frames.Add(bytes, 1 << 20, charged);
    FANOUT_CHECK(first && charged >= 65536);
    FANOUT_CHECK(frames.Find(first, bytes.size() + 1).empty());
    for (int i = 1; i < 4; ++i) {
        bytes.front()     = static_cast<unsigned char>(i);
        const auto ticket = frames.Add(bytes, 0, charged);
        FANOUT_CHECK(ticket && std::ranges::equal(frames.Find(ticket, bytes.size()), bytes));
    }
    FANOUT_CHECK(!frames.Add(bytes, 0, charged));
    const auto original = frames.Find(first, bytes.size());
    FANOUT_CHECK(!original.empty() && original.front() == 17);
    charged -= frames.Clear();
    FANOUT_CHECK(!charged && frames.Find(first, 1).empty());
    const auto fresh = frames.Add(bytes, 1 << 20, charged);
    FANOUT_CHECK(fresh && fresh != first && frames.Find(first, 1).empty());
    FANOUT_CHECK(std::ranges::equal(frames.Find(fresh, bytes.size()), bytes));
    FANOUT_CHECK(charged == frames.Clear() && !frames.Clear());
}

/**
 * @brief Stress cross-descriptor visibility, retry sources, stale names and checkout.
 * @param path Private copy of a populated seed with one retained version.
 */
void Verify(const Path& path) {
    VerifyFrames();
    constexpr int    count = 17000;
    WorkspaceFixture fixture;
    Volume           volume;
    Options          options;
    options.writeback_interval_ms_ = 0;
    options.gc_interval_ms_        = 0;
    FANOUT_CHECK(fixture.Attach(volume, path, options, false));
    std::vector<Snapshot> history;
    FANOUT_CHECK(volume.Snapshots(history) == 0 && history.size() == 1);
    const auto         original = history.front().version_;
    std::vector<int>   handles(count);
    std::vector<Block> expected(count);
    Block              actual{};
    for (int i = 0; i < count; ++i) {
        handles[i] = volume.Open(Name(i), O_RDWR);
        FANOUT_CHECK(handles[i] >= 0);
        FANOUT_CHECK(volume.Pread(handles[i], actual.data(), sizeof(actual), 0) == sizeof(actual));
        FANOUT_CHECK(actual == Image(i, 0));
    }
    const auto put = [&](int i, const Block& bytes) {
        FANOUT_CHECK(volume.Pwrite(handles[i], bytes.data(), sizeof(bytes), 0) == sizeof(bytes));
        expected[i] = bytes;
    };
    const int  last   = count - 1;
    const auto name   = Name(last);
    const int  reader = volume.Open(name, O_RDONLY);
    FANOUT_CHECK(reader >= 0);

    /*
     * The first group changes no bytes. It must not make a new snapshot
     * possible even when the writer uses a newly allocated page map.
     */
    FANOUT_CHECK(volume.Pread(reader, actual.data(), sizeof(actual), 0) == sizeof(actual));
    FANOUT_CHECK(actual == Image(last, 0));
    for (int offset = 0; offset < kGroup; ++offset) {
        for (int i = offset; i < count; i += kGroup) {
            put(i, Image(i, 0));
        }
    }
    std::int64_t revision = 0;
    FANOUT_CHECK(volume.Flush() == 0);
    /*
     * A transaction can coalesce repeated ancestor updates only up to the
     * last child of each directory. The final child also owns the root.
     */
    Version child, directory;
    for (int i = kGroup - 1; i < count; i += kGroup) {
        const auto pathName = Name(i);
        FANOUT_CHECK(volume.Stat(pathName, child) == 0);
        FANOUT_CHECK(volume.Stat(pathName.substr(0, pathName.rfind('/')), directory) == 0);
        FANOUT_CHECK(child.version_ == directory.version_);
    }
    FANOUT_CHECK(volume.Stat("/", directory) == 0 && child.version_ == directory.version_);
    FANOUT_CHECK(volume.CreateSnapshot(revision) < 0 && errno == EALREADY);
    for (int i = 0; i < count; ++i) {
        put(i, i % 11 ? Image(i, 1) : Block{});
    }
    put(last, Image(0, 1));
    put(last - 1, Image(0, 1));
    FANOUT_CHECK(volume.Read(reader, actual.data(), 117) == 117);
    FANOUT_CHECK(!std::memcmp(actual.data(), expected[last].data(), 117));
    FANOUT_CHECK(volume.Pread(reader, actual.data(), 31, 901) == 31);
    FANOUT_CHECK(!std::memcmp(
        actual.data(), reinterpret_cast<const char*>(expected[last].data()) + 901, 31));
    std::vector<unsigned char> bytes;
    FANOUT_CHECK(
        volume.ReadFile(name, bytes) == 0 && bytes.size() == sizeof(Block) &&
        !std::memcmp(bytes.data(), expected[last].data(), bytes.size()));
    FANOUT_CHECK(volume.Pwrite(handles[last], "patch", 5, 173) == 5);
    std::memcpy(reinterpret_cast<char*>(expected[last].data()) + 173, "patch", 5);
    FANOUT_CHECK(
        volume.Pread(reader, actual.data(), sizeof(actual), 0) == sizeof(actual) &&
        actual == expected[last]);
    FANOUT_CHECK(volume.Close(handles[last - 1]) == 0);
    handles[last - 1] = -1;
    FANOUT_CHECK(volume.Flush() == 0 && volume.CreateSnapshot(revision) == 0);
    FANOUT_CHECK(volume.Batch([&](Volume& batch) {
        FANOUT_CHECK(batch.Pwrite(handles[last], "abort", 5, 710) == 5);
        errno = ECANCELED;
        return -1;
    }) < 0);
    FANOUT_CHECK(
        volume.Pread(reader, actual.data(), sizeof(actual), 0) == sizeof(actual) &&
        actual == expected[last]);
    for (const int fd : handles) {
        FANOUT_CHECK(fd < 0 || volume.Close(fd) == 0);
    }
    FANOUT_CHECK(volume.Rename(name, "/replacement") == 0);
    FANOUT_CHECK(volume.Unlink("/replacement") == 0);
    const int fresh = volume.Open(name, O_CREAT | O_EXCL | O_RDWR);
    FANOUT_CHECK(fresh >= 0 && volume.Write(fresh, "new", 3) == 3);
    FANOUT_CHECK(
        volume.Pread(reader, actual.data(), sizeof(actual), 0) == sizeof(actual) &&
        actual == expected[last]);
    FANOUT_CHECK(volume.Close(reader) == 0 && volume.Close(fresh) == 0);
    FANOUT_CHECK(volume.Truncate(Name(0), 0) == 0 && volume.Rollback(original) == 0);
    FANOUT_CHECK(fixture.Detach(volume));

    Volume reopened;
    FANOUT_CHECK(fixture.Attach(reopened, path, options, false));
    for (int i = 0; i < count; ++i) {
        const auto initial = Image(i, 0);
        FANOUT_CHECK(
            reopened.ReadFile(Name(i), bytes) == 0 && bytes.size() == sizeof(Block) &&
            !std::memcmp(bytes.data(), initial.data(), bytes.size()));
        FANOUT_CHECK(
            reopened.ReadFileVersion(Name(i), revision, bytes) == 0 &&
            bytes.size() == sizeof(Block) &&
            !std::memcmp(bytes.data(), expected[i].data(), bytes.size()));
    }
    FANOUT_CHECK(reopened.Rollback(revision) == 0);
    FANOUT_CHECK(
        reopened.ReadFile(name, bytes) == 0 && bytes.size() == sizeof(Block) &&
        !std::memcmp(bytes.data(), expected[last].data(), bytes.size()));
    FANOUT_CHECK(fixture.Detach(reopened));
    std::puts("verified packed, alias, partial, abort, replace and rollback");
}

/**
 * @brief Overwrite both sides of timer boundaries after the initial 17,000 images.
 */
constexpr std::array kRepeated = {0, 4095, 4096, 8191, 16383};

/**
 * @brief Stage one default-sized mixed group on a private copy and wait at both barriers.
 * @param root Temporary test directory with an immutable seed and no existing probe.
 * @param count Number of distinct whole-file overwrites.
 * @param timed Publish interleaved overwrites through the background timer.
 */
void PublishProbe(const Path& root, int count, bool timed) {
    FANOUT_CHECK(std::filesystem::copy_file(root / "volume", root / "probe"));
    WorkspaceFixture fixture;
    Options          options;
    options.writeback_interval_ms_ = timed ? 500 : 0;
    options.gc_interval_ms_        = 0;
    Volume volume;
    FANOUT_CHECK(fixture.Attach(volume, root / "probe", options, false));
    std::vector<int> writers(count);
    for (int i = 0; i < count; ++i) {
        writers[i] = volume.Open(Name(i), O_RDWR);
        FANOUT_CHECK(writers[i] >= 0);
    }
    const auto start = Clock::now();
    const auto put   = [&](int i, unsigned revision) {
        const auto bytes = Image(i, revision);
        FANOUT_CHECK(volume.Pwrite(writers[i], bytes.data(), sizeof(bytes), 0) == sizeof(bytes));
    };
    for (int i = 0; i < count; ++i) {
        put(i, 1);
    }
    std::int64_t initial = 0;
    if (timed) {
        for (const auto i : kRepeated) {
            put(i, 2);
        }
        FANOUT_CHECK(volume.PendingBytes(initial) == 0 && initial > 0);
        FANOUT_CHECK(
            Clock::now() - start < std::chrono::milliseconds(options.writeback_interval_ms_));
    }
    std::puts("pending");
    std::fflush(stdout);
    FANOUT_CHECK(std::getchar() == 'f');
    if (timed) {
        bool signalled = false;
        for (;;) {
            std::int64_t bytes = 0;
            FANOUT_CHECK(volume.PendingBytes(bytes) == 0);
            if (!signalled && bytes < initial) {
                FANOUT_CHECK(bytes > 0);
                std::puts("slice");
                std::fflush(stdout);
                signalled = true;
            }
            if (!bytes) {
                break;
            }
            FANOUT_CHECK(Clock::now() - start < std::chrono::seconds(30));
            std::this_thread::sleep_for(std::chrono::microseconds(100));
        }
    }
    FANOUT_CHECK(volume.Flush() == 0);
    std::puts("durable");
    std::fflush(stdout);
    static_cast<void>(std::getchar());
    FANOUT_CHECK(fixture.Detach(volume));
}

/**
 * @brief Require the same exact publication prefix and immutable history across two opens.
 * @param root Private directory of the interrupted child.
 * @param count Number of files in the publication.
 * @param timed Accept complete timer slices in addition to the two barrier outcomes.
 */
void RecoverProbe(const Path& root, int count, bool timed) {
    int result = -1;
    for (int pass = 0; pass < 2; ++pass) {
        WorkspaceFixture fixture;
        Volume           volume;
        FANOUT_CHECK(fixture.Attach(volume, root / "probe", Options{}, false));
        std::vector<Snapshot> snapshots;
        FANOUT_CHECK(volume.Snapshots(snapshots) == 0 && snapshots.size() == 1);
        std::vector<unsigned char> bytes;
        int                        prefix   = 0;
        bool                       complete = false;
        for (int i = 0; i < count; ++i) {
            const auto original = Image(i, 0);
            FANOUT_CHECK(volume.ReadFile(Name(i), bytes) == 0 && bytes.size() == sizeof(Block));
            if (!std::memcmp(bytes.data(), original.data(), bytes.size())) {
                FANOUT_CHECK(!complete);
            } else {
                FANOUT_CHECK(i == prefix);
                if (!i && timed) {
                    complete = !std::memcmp(bytes.data(), Image(i, 2).data(), bytes.size());
                }
                const auto repeated = std::ranges::find(kRepeated, i) != kRepeated.end();
                const auto live     = Image(i, complete && repeated ? 2 : 1);
                FANOUT_CHECK(!std::memcmp(bytes.data(), live.data(), bytes.size()));
                ++prefix;
            }
            FANOUT_CHECK(
                volume.ReadFileVersion(Name(i), snapshots.front().version_, bytes) == 0 &&
                bytes.size() == sizeof(Block) &&
                !std::memcmp(bytes.data(), original.data(), bytes.size()));
        }
        FANOUT_CHECK(
            !prefix || (prefix == count ? !timed || complete : timed && prefix % 4096 == 0));
        FANOUT_CHECK(!pass || result == prefix);
        result = prefix;
        FANOUT_CHECK(volume.VerifyStorage() == 0 && fixture.Detach(volume));
    }
    if (!result || result == count) {
        std::puts(result ? "new" : "old");
    } else {
        std::printf("prefix-%d\n", result);
    }
}

}

/**
 * @brief Build an immutable seed or measure a fresh physical copy with default options.
 * @param argc Argument count.
 * @param argv Mode, seed directory, addressable files, active files, requests and seed.
 * @return Zero only after all expected byte comparisons succeed.
 */
int main(int argc, char** argv) {
    FANOUT_CHECK(argc == 4 || argc == 7);
    const auto mode = std::string_view(argv[1]);
    const Path root = argv[2];
    const int  span = std::atoi(argv[3]);
    FANOUT_CHECK(span > 0 && span <= 1000000);
    if (argc == 4 && mode == "seed") {
        Seed(root, span);
        return 0;
    }
    if (argc == 4 && (mode == "publish" || mode == "publish-timed") && span == 17000) {
        PublishProbe(root, span, mode == "publish-timed");
        return 0;
    }
    if (argc == 4 && (mode == "recover" || mode == "recover-timed") && span == 17000) {
        RecoverProbe(root, span, mode == "recover-timed");
        return 0;
    }
    const bool verify = argc == 4 && mode == "verify" && span >= 17000;
    FANOUT_CHECK(verify || (argc == 7 && (mode == "run" || mode == "trace")));
    const int active = verify ? span : std::atoi(argv[4]), count = verify ? 1 : std::atoi(argv[5]);
    FANOUT_CHECK(active > 0 && active <= span && count > 0 && count <= 10000000);
    const auto seed = verify ? 0 : static_cast<unsigned>(std::strtoul(argv[6], nullptr, 10));
    if (mode == "trace") {
        FANOUT_CHECK(root == "-" && span == active);
        std::vector<int> ids(span), requests(count), peers(count);
        Schedule(ids, requests, peers, active, seed);
        std::printf("%d %d\n", span, count);
        for (auto id : ids) {
            std::printf("%d\n", id);
        }
        for (int i = 0; i < count; ++i) {
            std::printf("%d %d\n", requests[i], peers[i]);
        }
        FANOUT_CHECK(std::fflush(stdout) == 0 && !std::ferror(stdout));
        return 0;
    }
    const auto dir = std::filesystem::temp_directory_path() /
                     ("strata-fanout-" + std::to_string(std::random_device{}()));
    FANOUT_CHECK(std::filesystem::create_directory(dir));
    FANOUT_CHECK(std::filesystem::copy_file(root / "volume", dir / "volume"));
    if (verify) {
        Verify(dir / "volume");
    } else {
        Exercise(dir / "volume", span, active, count, seed);
    }
    FANOUT_CHECK(std::filesystem::remove_all(dir) > 0);
    return 0;
}
