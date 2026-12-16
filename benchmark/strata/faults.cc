/**
 * @file faults.cc
 * @brief Interrupt real foreground and background jobs and compare all recovered workspace bytes.
 */

#include "backend.h"
#include "fault-injector.h"

#include <components/strata/fs/dev.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <map>
#include <random>
#include <string_view>
#include <thread>

#include <poll.h>
#include <sys/wait.h>
#include <unistd.h>

#ifdef __APPLE__
#include <sys/clonefile.h>
#endif

namespace {

using namespace XOS::Strata;
using Bytes = std::vector<unsigned char>;
using Image = std::map<std::string, Bytes>;
using Path  = std::filesystem::path;
using Clock = std::chrono::steady_clock;
using Detail::FaultInjector;
using Detail::FaultNotice;

/**
 * @brief Every shuffled block exercises the same set of jobs on all three backends.
 */
constexpr std::array                       kBackends{"sqlite", "log", "wal"};
constexpr std::array<std::string_view, 20> kJobs{
    "create", "folder",   "rename",    "delete",   "truncate", "clear",   "sparse",
    "batch",  "snapshot", "rollback",  "prune",    "gc",       "compact", "flush",
    "fsync",  "pressure", "writeback", "shutdown", "attach",   "read"};

/**
 * @brief Report the exact failing condition. Do not unwind a partially written volume.
 * @param ok Expected result.
 * @param line Source line number.
 * @param expression Printable invariant.
 */
void Check(bool ok, int line, const char* expression) {
    if (!ok) {
        std::fprintf(stderr, "faults:%d errno=%d pid=%d %s\n", line, errno, getpid(), expression);
        std::_Exit(97);
    }
}

#define STRATA_CHECK(test) Check((test), __LINE__, #test)

/**
 * @brief Exercise short segment boundaries and real journal barriers without unrelated timers.
 * @param mode Backend index.
 * @return Configuration shared by seeding, mutation and verification.
 */
Options Configuration(int mode) {
    if (TestDefaults()) {
        return TestOptions();
    }
    Options options;
    options.metadata_backend_          = mode ? MetadataBackend::LOG : MetadataBackend::SQLITE;
    options.log_wal_                   = mode == 2;
    options.metadata_checkpoint_bytes_ = 32768;
    options.writeback_interval_ms_     = 0;
    options.gc_interval_ms_            = 0;
    options.page_size_                 = 4096;
    options.block_size_                = 16384;
    options.cache_bytes_               = 32768;
    options.reclaim_segments_          = 2;
    options.retention_                 = 4;
    return options;
}

/**
 * @brief Generate bytes from the test seed independently in each process.
 * @param seed Data seed.
 * @param length Byte count.
 * @return Incompressible payload with deterministic content.
 */
Bytes Pattern(unsigned seed, std::size_t length) {
    std::mt19937 random(seed);
    Bytes        bytes(length);
    std::generate(bytes.begin(), bytes.end(), [&] { return random(); });
    return bytes;
}

/**
 * @brief Compute the reference workspace from deterministic inputs alone.
 * @param generation One of the two confirmed snapshots or the unsnapshotted third head.
 * @return All expected regular file paths and bytes.
 */
Image Model(int generation) {
    Image image;
    image["/one"]    = Pattern(82, 16417);
    image["/two"]    = Pattern(93, 24589);
    image["/victim"] = Bytes(5001, 'a');
    for (int i = 2; i <= generation; ++i) {
        const auto patch = Pattern(i + 310, 517);
        std::copy(patch.begin(), patch.end(), image["/one"].begin() + 4091 * (i - 1));
        image["/two"][i * 777] = static_cast<unsigned char>(i);
    }
    if (generation == 3) {
        image["/anchor"] = Pattern(126, 4096);
    }
    return image;
}

/**
 * @brief Apply an existing deterministic input as a new file without implicit truncation.
 * @param volume Locked test transaction.
 * @param path New absolute regular path.
 * @param bytes Initial file content.
 */
void Create(Volume& volume, const std::string& path, const Bytes& bytes) {
    const int fd = volume.Open(path, O_CREAT | O_EXCL | O_RDWR);
    STRATA_CHECK(
        fd >= 0 &&
        volume.Write(fd, bytes.data(), bytes.size()) == static_cast<std::int64_t>(bytes.size()));
    STRATA_CHECK(volume.Close(fd) == 0);
}

/**
 * @brief Reuse the identical interruption and byte oracle for both host layouts.
 * @param volume Fresh child handle.
 * @param file Physical container under test.
 * @param options Test policy.
 * @param create True only while preparing the closed baseline.
 * @return True for a fully attached filesystem.
 */
bool Bind(Volume& volume, const Path& file, const Options& options, bool create = false) {
    if (!std::getenv("STRATA_TEST_WORKSPACES")) {
        return volume.Attach(file, options) == 0;
    }
    Dev::WorkspaceVolume directory;
    if (directory.Open(file) != Dev::Status::SUCCESS) {
        return false;
    }
    const auto result = create ? directory.CreateWorkspace("test", volume, options)
                               : directory.OpenWorkspace("test", volume, options);
    return result == Dev::Status::SUCCESS;
}

/**
 * @brief Seed a reusable, closed volume with two snapshots and pending relocation work.
 * @param file Destination in a private temporary directory.
 * @param mode Backend index.
 * @return Durable snapshot identifiers in increasing order.
 */
std::array<std::int64_t, 2> Seed(const Path& file, int mode) {
    Volume volume;
    STRATA_CHECK(Bind(volume, file, Configuration(mode), true));
    std::array<std::int64_t, 2> ids{};
    STRATA_CHECK(volume.Batch([&](Volume& batch) {
        for (const auto& [path, bytes] : Model(1)) {
            Create(batch, path, bytes);
        }
        return 0;
    }) == 0);
    STRATA_CHECK(volume.CreateSnapshot(ids[0], "first") == 0);
    for (int generation = 2; generation <= 3; ++generation) {
        STRATA_CHECK(volume.Batch([&](Volume& batch) {
            const int  a     = batch.Open("/one", O_RDWR);
            const int  b     = batch.Open("/two", O_RDWR);
            const auto patch = Pattern(generation + 310, 517);
            const auto byte  = static_cast<unsigned char>(generation);
            STRATA_CHECK(a >= 0 && b >= 0);
            STRATA_CHECK(batch.Pwrite(a, patch.data(), 517, 4091 * (generation - 1)) == 517);
            STRATA_CHECK(batch.Pwrite(b, &byte, 1, generation * 777) == 1);
            STRATA_CHECK(batch.Close(a) == 0 && batch.Close(b) == 0);
            return 0;
        }) == 0);
        if (generation == 2) {
            STRATA_CHECK(volume.CreateSnapshot(ids[1], "second") == 0);
        }
    }

    /*
     * A live tail after a reclaimable extent ensures that maintenance has
     * actual work. A cut in the worker can interrupt reference replacement.
     */
    STRATA_CHECK(volume.Batch([&](Volume& batch) {
        Create(batch, "/gap", Pattern(222, 81920));
        Create(batch, "/anchor", Pattern(126, 4096));
        return 0;
    }) == 0);
    STRATA_CHECK(volume.Unlink("/gap") == 0 && volume.Flush() == 0);
    STRATA_CHECK(volume.VerifyStorage() == 0 && volume.Shutdown() == 0);
    return ids;
}

/**
 * @brief Alternate short creates with writes spanning multiple full content pages.
 * @param seed Replayed operation seed.
 * @return Exact logical file length used by the writer and reference image.
 */
constexpr std::size_t CreationLength(unsigned seed) {
    return seed & 1U ? 12290 : 135330;
}

/**
 * @brief Derive the complete candidate result without querying the tested engine.
 * @param job Scenario name.
 * @param seed Patch and offset seed.
 * @return Only legal alternative to the pre-transaction image.
 */
Image Candidate(std::string_view job, unsigned seed) {
    auto model = Model(3);
    if (job == "create") {
        model["/created"] = Pattern(seed, CreationLength(seed));
    } else if (job == "folder") {
        model["/dir/two"] = model.at("/two");
        model.erase("/two");
        model["/dir/new"] = Pattern(seed, 919);
    } else if (job == "rename") {
        model["/victim"] = model.at("/one");
        model.erase("/one");
    } else if (job == "delete") {
        model.erase("/two");
    } else if (job == "truncate") {
        model["/two"].resize(1 + seed % 16384);
    } else if (job == "clear") {
        model["/two"].clear();
    } else if (job == "sparse") {
        auto& data = model["/one"];
        data.resize(71312 + seed % 4096);
        const auto patch = Pattern(seed, 603);
        data.insert(data.end(), patch.begin(), patch.end());
    } else if (job == "pressure") {
        for (int i = 0; i < 8; ++i) {
            const auto patch = Pattern(seed + i + 8, 4096);
            auto&      bytes = model.at(i % 2 ? "/two" : "/one");
            std::copy(patch.begin(), patch.end(), bytes.begin() + i / 2 * 4096);
        }
    } else if (
        job == "batch" || job == "flush" || job == "fsync" || job == "writeback" ||
        job == "shutdown") {
        const auto patch = Pattern(seed, 8192);
        std::copy(patch.begin(), patch.end(), model["/one"].begin() + 4095);
        std::copy_n(patch.begin(), 4111, model["/two"].begin() + 8191);
        model["/one"][4117] = 169;
    } else if (job == "rollback") {
        return Model(1);
    }
    return model;
}

/**
 * @brief Overwrite two files with cross-page and overlapping edits.
 * @param volume Current volume or explicit batch.
 * @param seed Data seed.
 * @return Descriptor of the first file for explicit synchronization.
 */
int Patch(Volume& volume, unsigned seed) {
    const auto patch = Pattern(seed, 8192);
    const int  left  = volume.Open("/one", O_RDWR);
    const int  right = volume.Open("/two", O_RDWR);
    STRATA_CHECK(left >= 0 && right >= 0);
    STRATA_CHECK(volume.Pwrite(left, patch.data(), patch.size(), 4095) == 8192);
    STRATA_CHECK(volume.Pwrite(right, patch.data(), 4111, 8191) == 4111);
    const unsigned char changed = 169;
    STRATA_CHECK(volume.Pwrite(left, &changed, 1, 4117) == 1);
    return left;
}

/**
 * @brief Interrupt the write that forces a full group out of a small writeback cache.
 * @param volume Reopened private volume with no cached file images.
 * @param probe Native event controller.
 * @param seed Reproducible data seed.
 * @param grouped Exercise an already active pressure WAL on the buffered LOG backend.
 */
void Pressure(Volume& volume, FaultInjector& probe, unsigned seed, bool grouped) {
    /*
     * Alternate two independent writers for each file. Switching a descriptor
     * must not publish a prefix of the group before the injected failure.
     */
    const int handles[] = {
        volume.Open("/one", O_RDWR),
        volume.Open("/two", O_RDWR),
        volume.Open("/one", O_RDWR),
        volume.Open("/two", O_RDWR)};
    for (int fd : handles) {
        STRATA_CHECK(fd >= 0);
    }
    if (grouped) {
        /*
         * Arm the generation with a full group, then restore the exact
         * original image in a second group. Interrupt the next spill with a
         * pending predecessor. The only valid live images remain old and new.
         */
        const auto original = Model(3);
        for (int i = 0; i < 16; ++i) {
            const auto& bytes  = original.at(i % 2 ? "/two" : "/one");
            const auto  offset = i % 8 / 2 * 4096;
            const auto  patch  = Pattern(seed + i + 32, 4096);
            const auto* input  = i < 8 ? patch.data() : bytes.data() + offset;
            STRATA_CHECK(volume.Pwrite(handles[i % 4], input, 4096, offset) == 4096);
        }
    }
    for (int i = grouped ? 8 : 0; i < 16; ++i) {
        const auto patch = Pattern(seed + i, 4096);
        const int  cell  = (i < 8 ? i % 4 : i - 8) / 2;
        STRATA_CHECK(volume.Pwrite(handles[i % 4], patch.data(), 4096, cell * 4096) == 4096);
    }

    /*
     * Rewriting an identical cell makes both sides of the spill have
     * exactly the same final model, even if the second group is still dirty.
     */
    const auto last = Pattern(seed + 15, 4096);
    probe.Arm();
    STRATA_CHECK(volume.Pwrite(handles[1], last.data(), 4096, 3 * 4096) == 4096);
    STRATA_CHECK(volume.Fsync(handles[1]) == 0);
}

/**
 * @brief Interrupt both individual operations and private compound transactions.
 * @param volume Exclusive test instance.
 * @param probe Native event controller.
 * @param job Selected case name.
 * @param seed Patch and offset seed.
 */
void Mutate(Volume& volume, FaultInjector& probe, std::string_view job, unsigned seed) {
    if (job == "create" || job == "folder" || job == "batch" || job == "sparse") {
        STRATA_CHECK(volume.Batch([&](Volume& batch) {
            if (job == "create") {
                Create(batch, "/created", Pattern(seed, CreationLength(seed)));
            } else if (job == "folder") {
                STRATA_CHECK(batch.Mkdir("/dir") == 0);
                probe.Application();
                STRATA_CHECK(batch.Rename("/two", "/dir/two") == 0);
                Create(batch, "/dir/new", Pattern(seed, 919));
            } else if (job == "sparse") {
                const int  fd   = batch.Open("/one", O_RDWR);
                const auto data = Pattern(seed, 603);
                STRATA_CHECK(
                    fd >= 0 && batch.Pwrite(fd, data.data(), 603, 71312 + seed % 4096) == 603);
            } else {
                Patch(batch, seed);
            }
            probe.Application();
            return 0;
        }) == 0);
    } else if (job == "rename") {
        STRATA_CHECK(volume.Rename("/one", "/victim") == 0);
    } else if (job == "delete") {
        STRATA_CHECK(volume.Unlink("/two") == 0);
    } else if (job == "truncate" || job == "clear") {
        STRATA_CHECK(volume.Truncate("/two", job == "clear" ? 0 : 1 + seed % 16384) == 0);
    } else if (job == "snapshot") {
        std::int64_t id = 0;
        STRATA_CHECK(volume.CreateSnapshot(id, "third") == 0);
    } else if (job == "rollback") {
        std::vector<Snapshot> views;
        STRATA_CHECK(volume.Snapshots(views) == 0 && views.size() == 2);
        STRATA_CHECK(volume.Rollback(views.back().version_) == 0);
    } else if (job == "prune") {
        STRATA_CHECK(volume.SetRetention(1) == 0);
    } else if (job == "gc" || job == "writeback") {
        STRATA_CHECK(volume.TriggerMaintenance() == 0 && volume.WaitForMaintenance() == 0);
    } else if (job == "compact") {
        STRATA_CHECK(volume.Compact() == 0);
    } else if (job == "shutdown") {
        STRATA_CHECK(volume.RequestShutdown() == 0 && volume.WaitForShutdown() == 0);
        return;
    } else if (job == "read") {
        Bytes bytes;
        STRATA_CHECK(volume.ReadFile("/one", bytes) == 0 && bytes == Model(3).at("/one"));
    } else {
        STRATA_CHECK(job == "flush");
    }
    STRATA_CHECK(volume.Flush() == 0);
}

/**
 * @brief Open the cloned baseline and stop only in the assigned phase.
 * @param file Private child volume.
 * @param mode Selected metadata backend.
 * @param job Selected foreground or worker operation.
 * @param seed Data seed.
 * @param pipe Notification descriptor.
 * @param target Positive boundary, zero for calibration or negative for jitter.
 */
[[noreturn]] void
Writer(const Path& file, int mode, std::string_view job, unsigned seed, int pipe, int target) {
    FaultInjector probe;
    probe.Install(pipe, target, job == "attach" || job == "read");
    Volume volume;
    if (job == "attach") {
        probe.Arm();
    }
    auto options = Configuration(mode);
    if (job == "pressure" && !TestDefaults()) {
        options.writeback_bytes_ = 8 * 4096 + 512;
        if (mode == 1) {
            options.metadata_checkpoint_bytes_ = 4LL << 20;
        }
    }
    STRATA_CHECK(Bind(volume, file, options));
    if (job == "pressure") {
        Pressure(volume, probe, seed, mode == 1);
    } else if (job == "fsync") {
        const int fd = Patch(volume, seed);
        probe.Arm();
        STRATA_CHECK(volume.Fsync(fd) == 0);
    } else if (job != "attach") {
        if (job == "flush" || job == "writeback" || job == "shutdown") {
            Patch(volume, seed);
        }
        probe.Arm();
        Mutate(volume, probe, job, seed);
    }
#ifdef STRATA_FAULT_SITES
    /*
     * The worker can still be starting when the foreground returns. Allow the
     * same callback path to run in a slower replay before closing the probe.
     */
    if (target & 1) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
#endif
    probe.Complete();
}

/**
 * @brief Read every reachable name, file length and byte, including the EOF boundary.
 * @param volume Freshly recovered subject.
 * @param id Zero for the live view or the exact saved snapshot identifier.
 * @return Observed image for whole-workspace equality checks.
 */
Image ReadImage(Volume& volume, std::int64_t id) {
    Image image;
    auto  list = [&](const std::string& path) {
        std::vector<std::string> names;
        STRATA_CHECK(
            (id ? volume.ReaddirVersion(path, id, names) : volume.Readdir(path, names)) == 0);
        STRATA_CHECK(std::is_sorted(names.begin(), names.end()));
        STRATA_CHECK(std::adjacent_find(names.begin(), names.end()) == names.end());
        return names;
    };
    auto readFile = [&](const std::string& path) {
        Version info;
        STRATA_CHECK((id ? volume.StatVersion(path, id, info) : volume.Stat(path, info)) == 0);
        STRATA_CHECK(
            (info.mode_ & 0170000) == 0100000 && info.size_ >= 0 &&
            info.size_ <= static_cast<std::int64_t>(CreationLength(0)));
        auto& bytes = image[path];
        if (id) {
            bytes.resize(info.size_ + 1);
            STRATA_CHECK(
                volume.PreadVersion(path, id, bytes.data(), bytes.size(), 0) == info.size_);
            bytes.resize(info.size_);
        } else {
            STRATA_CHECK(volume.ReadFile(path, bytes) == 0);
            STRATA_CHECK(static_cast<std::int64_t>(bytes.size()) == info.size_);
        }
    };
    for (const auto& name : list("/")) {
        if (name == "dir") {
            const auto children = list("/dir");
            STRATA_CHECK(!children.empty());
            for (const auto& child : children) {
                readFile("/dir/" + child);
            }
        } else {
            readFile("/" + name);
        }
    }
    return image;
}

/**
 * @brief Accept exactly the old or new atomic state. Never accept loss after acknowledgement.
 * @param volume Recovered instance.
 * @param ids Original durable catalog.
 * @param job Operation interrupted in the child.
 * @param seed Patch data seed.
 * @param required Whether completion or prior WAL acknowledgement requires the new state.
 * @param count Receives the number of complete historical images compared.
 * @return Zero for the old image, one for the new image, two when the operation preserves bytes.
 */
int Inspect(
    Volume&                            volume,
    const std::array<std::int64_t, 2>& ids,
    std::string_view                   job,
    unsigned                           seed,
    bool                               required,
    int&                               count) {
    STRATA_CHECK(volume.VerifyStorage() == 0);
    const auto actual   = ReadImage(volume, 0);
    const auto original = Model(3);
    const auto changed  = Candidate(job, seed);
    STRATA_CHECK(actual == changed || (!required && actual == original));
    std::vector<Snapshot> views;
    STRATA_CHECK(volume.Snapshots(views) == 0);
    count             = static_cast<int>(views.size());
    const bool added  = job == "snapshot" && count == 3;
    const bool pruned = job == "prune" && count == 1;
    STRATA_CHECK(added || pruned || count == 2);
    if (added) {
        STRATA_CHECK(views.front().version_ > ids[1] && views.front().label_ == "third");
        STRATA_CHECK(ReadImage(volume, views.front().version_) == original);
    }
    STRATA_CHECK(views[added].version_ == ids[1] && views[added].label_ == "second");
    STRATA_CHECK(ReadImage(volume, ids[1]) == Model(2));
    if (!pruned) {
        STRATA_CHECK(views.back().version_ == ids[0] && views.back().label_ == "first");
        STRATA_CHECK(ReadImage(volume, ids[0]) == Model(1));
    } else {
        Version info;
        STRATA_CHECK(volume.StatVersion("/one", ids[0], info) < 0 && errno == ENOENT);
    }
    if (job == "snapshot" || job == "prune") {
        STRATA_CHECK(!required || added || pruned);
        return added || pruned;
    }
    return changed == original ? 2 : actual == changed;
}

/**
 * @brief Wait for an explicit event, bounding a missing callback or hung worker.
 * @param fd Read end of the child notification pipe.
 * @param pid Positive child process identifier.
 * @return Complete atomic event.
 */
FaultNotice Await(int fd, pid_t pid) {
    pollfd      ready{fd, POLLIN, 0};
    FaultNotice notice;
    const auto  result = poll(&ready, 1, 30000);
    if (result != 1 || read(fd, &notice, sizeof(notice)) != sizeof(notice)) {
        int status = 0;
        kill(pid, SIGKILL);
        waitpid(pid, &status, 0);
        std::fprintf(stderr, "Missing child event status=%d poll=%d\n", status, result);
        STRATA_CHECK(false);
    }
    return notice;
}

/**
 * @brief Spawn one isolated writer. The parent never terminates an unrelated process.
 * @param program Absolute executable path.
 * @param file Test clone to mutate.
 * @param mode Backend index.
 * @param jobIndex Operation selector.
 * @param seed Random data seed.
 * @param target Zero for calibration, positive for a specific event or negative for timing.
 * @param delay Actual requested asynchronous delay in microseconds.
 * @param sites Optional destination for the calibration path in the instrumented binary.
 * @return Last observed event, including acknowledgements racing the kill.
 */
FaultNotice Interrupt(
    const Path&       program,
    const Path&       file,
    int               mode,
    int               jobIndex,
    unsigned          seed,
    int               target,
    int               delay,
    std::vector<int>* sites = nullptr) {
    int pipefd[2];
    STRATA_CHECK(pipe(pipefd) == 0);
    const auto backend = std::to_string(mode);
    const auto job     = std::to_string(jobIndex);
    const auto input   = std::to_string(seed);
    const auto channel = std::to_string(pipefd[1]);
    const auto point   = std::to_string(target);
    const auto pid     = fork();
    STRATA_CHECK(pid >= 0);
    if (!pid) {
        close(pipefd[0]);
        execl(
            program.c_str(),
            program.c_str(),
            "child",
            file.c_str(),
            backend.c_str(),
            job.c_str(),
            input.c_str(),
            channel.c_str(),
            point.c_str(),
            static_cast<char*>(nullptr));
        std::_Exit(95);
    }
    STRATA_CHECK(close(pipefd[1]) == 0);
    auto notice = Await(pipefd[0], pid);
    STRATA_CHECK(!notice.event_);
    if (target < 0) {
        std::this_thread::sleep_for(std::chrono::microseconds(delay));
    } else {
        notice = Await(pipefd[0], pid);
        while (notice.event_ == 12 || (sites && notice.event_ == 11)) {
            if (notice.event_ == 11) {
                sites->push_back(notice.ordinal_);
            }
            notice = Await(pipefd[0], pid);
        }
    }
    if (target) {
        STRATA_CHECK(kill(pid, SIGKILL) == 0);
    }
    int status = 0;
    STRATA_CHECK(waitpid(pid, &status, 0) == pid);
    if (!target) {
        STRATA_CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0 && notice.event_ == 1);
    } else {
        STRATA_CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL);
    }
    if (target < 0) {
        FaultNotice last;
        const auto  received = read(pipefd[0], &last, sizeof(last));
        STRATA_CHECK(received == 0 || received == sizeof(last));
        if (received) {
            STRATA_CHECK(last.event_ == 1);
            notice = last;
        }
    }
    STRATA_CHECK(close(pipefd[0]) == 0);
    return notice;
}

/**
 * @brief Start each trial from an independent copy of a confirmed baseline.
 * @param source Closed template belonging to this controller.
 * @param file Unique disposable target, never an existing user file.
 */
void Clone(const Path& source, const Path& file) {
#ifdef __APPLE__
    if (clonefile(source.c_str(), file.c_str(), 0) == 0) {
        return;
    }
#endif
    std::error_code error;
    STRATA_CHECK(std::filesystem::copy_file(source, file, error) && !error);
}

#ifdef STRATA_FAULT_SITES
/**
 * @brief Interrupt every observed engine guard separately on a fresh copy of the same input.
 * @param program Instrumented executable.
 * @param root Private scratch directory.
 * @param jobIndex Scenario to enumerate.
 * @param seed Identical data and offsets for calibration and replays.
 * @return Nonzero if any previously reached guard could not be interrupted.
 */
int Sweep(const Path& program, const Path& root, int jobIndex, unsigned seed) {
    STRATA_CHECK(TestDefaults() && jobIndex >= 0 && jobIndex < static_cast<int>(kJobs.size()));
    const int        mode     = TestOptions().log_wal_ ? 2 : 1;
    const auto       job      = kJobs[jobIndex];
    const auto       baseline = root / "seed";
    const auto       file     = root / "trial";
    const auto       ids      = Seed(baseline, mode);
    std::vector<int> sites;
    Clone(baseline, file);
    const auto census = Interrupt(program, file, mode, jobIndex, seed, 0, 0, &sites);
    STRATA_CHECK(census.event_ == 1 && !sites.empty());
    STRATA_CHECK(std::filesystem::remove(file));
    std::sort(sites.begin(), sites.end());
    STRATA_CHECK(std::adjacent_find(sites.begin(), sites.end()) == sites.end());
    std::fprintf(stderr, "job=%s calibrated=%zu\n", job.data(), sites.size());
    std::puts("job,seed,guard,worker,attempt,hit,state,history");
    int missed = 0;
    for (int target : sites) {
        bool hit = false;
        /*
         * A worker can lose a race with the foreground acknowledgement. Repeat
         * the five schedules on fresh clones without counting missed attempts
         * as hits. Every attempt must still pass both recovery checks.
         */
        constexpr int kSchedules = 5;
        constexpr int kAttempts  = 32;
        for (int attempt = 1; attempt <= kAttempts && !hit; ++attempt) {
            Clone(baseline, file);
            const int  policy    = (attempt - 1) % kSchedules;
            const int  requested = target + policy * Detail::kSiteStride;
            const auto notice    = Interrupt(program, file, mode, jobIndex, seed, requested, 0);
            hit                  = notice.event_ == 11;
            STRATA_CHECK(
                hit ? notice.ordinal_ == target && notice.worker_ == (target & 1)
                    : notice.event_ == 1);
            const bool required =
                !hit || (mode == 2 && (job == "writeback" || job == "flush" || job == "shutdown" ||
                                       job == "fsync" || job == "pressure"));
            int state = -1, images = 0;
            for (int iteration = 0; iteration < 2; ++iteration) {
                Volume volume;
                STRATA_CHECK(Bind(volume, file, Configuration(mode)));
                int       count  = 0;
                const int actual = Inspect(volume, ids, job, seed, required, count);
                if (iteration) {
                    STRATA_CHECK(actual == state && count == images);
                } else {
                    images = count;
                    state  = actual;
                    STRATA_CHECK(
                        volume.TriggerMaintenance() == 0 && volume.WaitForMaintenance() == 0);
                    STRATA_CHECK(volume.Flush() == 0);
                }
            }
            STRATA_CHECK(std::filesystem::remove(file));
            std::printf(
                "%s,%u,%d,%d,%d,%d,%d,%d\n",
                job.data(),
                seed,
                target / 2,
                target & 1,
                attempt,
                hit,
                state,
                images);
            std::fflush(stdout);
        }
        missed += !hit;
    }
    std::fprintf(stderr, "job=%s missed=%d\n", job.data(), missed);
    return missed ? 1 : 0;
}
#endif

}

/**
 * @brief Alternate randomized terminations across the complete job and backend matrix.
 * @param argc Trial count and seed, optional dense, cascade or acknowledged mode, or private child
 * parameters.
 * @param argv Child mode is entered exclusively by the controller with its private clone.
 * @return Zero after every requested termination and all recovery checks have succeeded.
 */
int main(int argc, char** argv) {
    if (argc == 8 && std::string_view(argv[1]) == "child") {
        const int mode = std::atoi(argv[3]), index = std::atoi(argv[4]);
        STRATA_CHECK(mode >= 0 && mode < 3 && index >= 0 && index < static_cast<int>(kJobs.size()));
        Writer(
            argv[2],
            mode,
            kJobs[index],
            static_cast<unsigned>(std::strtoul(argv[5], nullptr, 10)),
            std::atoi(argv[6]),
            std::atoi(argv[7]));
    }
#ifdef STRATA_FAULT_SITES
    STRATA_CHECK(argc == 4 && std::string_view(argv[1]) == "sites");
    const auto siteRoot =
        std::filesystem::temp_directory_path() / ("strata-sites-" + std::to_string(getpid()));
    STRATA_CHECK(std::filesystem::create_directory(siteRoot));
    const int status = Sweep(
        std::filesystem::absolute(argv[0]),
        siteRoot,
        std::atoi(argv[2]),
        static_cast<unsigned>(std::strtoul(argv[3], nullptr, 10)));
    STRATA_CHECK(std::filesystem::remove_all(siteRoot) > 0);
    return status;
#endif
    const bool confirmed = argc == 4 && std::string_view(argv[3]) == "acknowledged";
    const bool cascade   = argc == 4 && std::string_view(argv[3]) == "cascade";
    const bool dense     = cascade || (argc == 4 && std::string_view(argv[3]) == "dense");
    STRATA_CHECK(argc == 3 || confirmed || dense);
    const int count = std::atoi(argv[1]);
    STRATA_CHECK(count > 0 && count <= 100000);
    const auto   startSeed = static_cast<unsigned>(std::strtoul(argv[2], nullptr, 10));
    std::mt19937 random(startSeed);
    const auto   program = std::filesystem::absolute(argv[0]);
    const auto   root =
        std::filesystem::temp_directory_path() /
        ("strata-faults-" + std::to_string(getpid()) + "-" + std::to_string(startSeed));
    STRATA_CHECK(std::filesystem::create_directory(root));
    std::array<std::array<std::int64_t, 2>, 3> catalog{};
    /*
     * The default-only sweep uses the public options on each open. The pressure
     * trace still exercises alternating writes without forcing a smaller budget.
     */
    const bool    defaults = TestDefaults();
    constexpr int kFirst   = SupportsBackend(MetadataBackend::SQLITE) ? 0 : 1;
    const auto    first    = defaults ? (TestOptions().log_wal_ ? 2 : 1) : kFirst;
    const int     backends = defaults ? 1 : static_cast<int>(kBackends.size()) - first;
    for (int backend = first; backend < first + backends; ++backend) {
        catalog[backend] = Seed(root / kBackends[backend], backend);
    }
    const auto                                       cases = kJobs.size() * backends;
    std::array<int, kJobs.size() * kBackends.size()> order{}, limits{}, visits{};
    for (std::size_t i = 0; i < cases; ++i) {
        order[i] = static_cast<int>(i);
    }
    if (cascade) {
        std::fputs("seed,trial,round,target,event,ordinal,worker\n", stderr);
    }
    std::puts(
        "seed,trial,mode,job,input,target,delay_us,event,ordinal,worker,journal,state,history,"
        "reopen_us,rechecked");
    for (int trial = 0; trial < count; ++trial) {
        if (!(trial % cases)) {
            std::shuffle(order.begin(), order.begin() + cases, random);
        }
        const auto     index = order[trial % cases];
        const int      mode = first + index % backends, jobIndex = index / backends;
        const auto     job      = kJobs[jobIndex];
        const auto     baseline = root / kBackends[mode];
        const auto     folder   = root / "case";
        const auto     file     = folder / "volume";
        const unsigned input    = random();
        if (!confirmed && !limits[index]) {
            /*
             * Calibration executes the complete operation once, without a
             * kill. This measures real event counts for this backend only.
             */
            STRATA_CHECK(std::filesystem::create_directory(folder));
            Clone(baseline, file);
            const auto complete = Interrupt(program, file, mode, jobIndex, input, 0, 0);
            limits[index]       = complete.ordinal_;
            STRATA_CHECK(limits[index] > 0);
            STRATA_CHECK(std::filesystem::remove_all(folder) > 0);
        }

        /*
         * A separate sweep stops only after the successful return. The
         * normal randomized matrix never counts these as operation cuts.
         */
        // Walk every calibrated ordinal before mixing targeted and timed kills.
        int target = std::numeric_limits<int>::max();
        if (dense && visits[index] < limits[index]) {
            target = ++visits[index];
        } else if (!confirmed) {
            target = random() % (dense ? 20 : 4) == 0
                         ? -1
                         : 1 + static_cast<int>(random() % limits[index]);
        }
        const int delay = target < 0 ? static_cast<int>(random() % 2501) : 0;
        STRATA_CHECK(std::filesystem::create_directory(folder));
        Clone(baseline, file);
        if (!cascade && (!dense || trial % 250 == 0)) {
            std::fprintf(
                stderr,
                "trial %d %s %s input %u point %d of %d delay %d\n",
                trial + 1,
                kBackends[mode],
                job.data(),
                input,
                target,
                limits[index],
                delay);
        }
        const auto notice = Interrupt(program, file, mode, jobIndex, input, target, delay);
        STRATA_CHECK(!confirmed || notice.event_ == 1);
        if (cascade) {
            /*
             * Keep the interrupted volume. Kill three successive attempts to
             * recover it before allowing any verifier or cleanup to finish.
             */
            constexpr auto kAttach =
                std::find(kJobs.begin(), kJobs.end(), "attach") - kJobs.begin();
            static_assert(kAttach < kJobs.size());
            for (int round = 1; round <= 3; ++round) {
                const int  cut   = 1 + static_cast<int>(random() % (round * 8));
                const auto retry = Interrupt(program, file, mode, kAttach, input, cut, 0);
                STRATA_CHECK(retry.event_ == 1 || (retry.event_ > 1 && retry.ordinal_ == cut));
                std::fprintf(
                    stderr,
                    "%u,%d,%d,%d,%s,%d,%d\n",
                    startSeed,
                    trial + 1,
                    round,
                    cut,
                    FaultInjector::names_[retry.event_],
                    retry.ordinal_,
                    retry.worker_);
            }
        }
        const bool acknowledged =
            notice.event_ == 1 ||
            (mode == 2 && (job == "writeback" || job == "flush" || job == "shutdown" ||
                           job == "fsync" || job == "pressure"));
        const bool recheck = cascade || job == "gc" || job == "writeback" || job == "shutdown" ||
                             job == "compact" || trial % 17 == 0;
        int        state = 0, images = 0;
        const auto start   = Clock::now();
        double     elapsed = 0;
        {
            Volume recovered;
            STRATA_CHECK(Bind(recovered, file, Configuration(mode)));
            elapsed = std::chrono::duration<double, std::micro>(Clock::now() - start).count();
            state   = Inspect(recovered, catalog[mode], job, input, acknowledged, images);
            if (recheck) {
                STRATA_CHECK(
                    recovered.TriggerMaintenance() == 0 && recovered.WaitForMaintenance() == 0);
                STRATA_CHECK(recovered.Flush() == 0);
            }
        }
        if (recheck) {
            Volume reopened;
            STRATA_CHECK(Bind(reopened, file, Configuration(mode)));
            int again = 0;
            STRATA_CHECK(
                Inspect(reopened, catalog[mode], job, input, acknowledged, again) == state);
            STRATA_CHECK(again == images);
        }
        STRATA_CHECK(std::filesystem::remove_all(folder) > 0);
        std::printf(
            "%u,%d,%s,%s,%u,%d,%d,%s,%d,%d,%d,%d,%d,%.3f,%d\n",
            startSeed,
            trial + 1,
            defaults ? (mode == 1 ? "default" : "default-wal") : kBackends[mode],
            job.data(),
            input,
            target,
            delay,
            FaultInjector::names_[notice.event_],
            notice.ordinal_,
            notice.worker_,
            notice.journal_,
            state,
            images,
            elapsed,
            recheck);
        std::fflush(stdout);
    }
    STRATA_CHECK(std::filesystem::remove_all(root) > 0);
    return 0;
}
