/**
 * @file compact-crash.cc
 * @brief Kill real compaction writers at calibrated host boundaries and verify live history.
 */

#include "receipt-io.h"

#include <components/strata/fs/database/storage.h>
#include <components/strata/fs/dev-cxx.h>

#include <array>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __APPLE__
#include <sys/clonefile.h>
#endif

namespace {

using namespace XOS::Strata;
using Dev::Status;
using Dev::Workspace;
using Dev::WorkspaceVolume;
using Path     = std::filesystem::path;
using Bytes    = std::vector<unsigned char>;
using Id       = std::int64_t;
using Counts   = std::array<int, 9>;
using Versions = std::array<Id, 2>;

/**
 * @brief Distinct execution paths. Every cut targets a move into an interior free slot.
 */
constexpr std::array kJobs{"direct", "queued", "live", "two-slices"};

/**
 * @brief Report only successful, independently checked samples.
 * @param valid Required invariant.
 * @param line Failing line number.
 * @param condition Assertion text for distinguishing a rejected control from a failed setup.
 */
void Check(bool valid, int line, const char* condition) {
    if (!valid) {
        std::fprintf(stderr, "compact-crash:%d errno=%d check=%s\n", line, errno, condition);
        std::_Exit(2);
    }
}

#define STRATA_CHECK(expr) Check((expr), __LINE__, #expr)
#define STRATA_OK(expr) STRATA_CHECK((expr) == Status::SUCCESS)

/**
 * @brief Precompute the two exact expected images before forking any test writer.
 * @param size Reference length in bytes.
 * @param seed Independent random stream.
 * @return Complete reference data.
 */
Bytes Image(unsigned size, unsigned seed) {
    Bytes        result(size);
    std::mt19937 random(seed);
    for (auto& value : result) {
        value = static_cast<unsigned char>(random());
    }
    return result;
}

/**
 * @brief A non-aligned historical extent and the replacement file.
 */
Bytes original;
Bytes replacement;

/**
 * @brief Construct one or two real holes before the still-live stream.
 * @param path Private new file.
 * @param two Reserve independent space before another live stream.
 * @return Confirmed immutable snapshot IDs for the survivor.
 */
Versions Seed(const Path& path, bool two) {
    WorkspaceVolume directory;
    STRATA_OK(directory.Open(path));
    STRATA_OK(directory.CreateWorkspace("retire"));
    if (two) {
        STRATA_OK(directory.CreateWorkspace("retire2"));
    }
    Workspace work;
    Versions  ids{};
    STRATA_OK(directory.CreateWorkspace("stay", work));
    STRATA_OK(work.WriteFile("/old", original));
    STRATA_OK(work.WriteFile("/gone", "pinned"));
    STRATA_OK(work.CreateVersion(ids[0], "initial"));
    STRATA_OK(work.ForkBranch("archive"));
    STRATA_OK(work.RemoveFile("/gone"));
    STRATA_OK(work.Rename("/old", "/live"));
    STRATA_OK(work.Truncate("/live", 0));
    STRATA_OK(work.WriteFile("/live", replacement));
    STRATA_OK(work.CreateVersion(ids[1], "edited"));
    STRATA_OK(work.Shutdown());
    if (two) {
        Workspace peer;
        STRATA_OK(directory.CreateWorkspace("peer", peer));
        STRATA_OK(peer.WriteFile("/live", original));
        STRATA_OK(peer.Shutdown());
        STRATA_OK(directory.DeleteWorkspace("retire2"));
    }
    STRATA_OK(directory.DeleteWorkspace("retire"));
    STRATA_OK(directory.Shutdown());
    return ids;
}

/**
 * @brief Require identical names, current data, branch tips and historical byte strings.
 * @param directory Freshly opened physical volume.
 * @param ids Acknowledged versions.
 * @param two Whether the additional peer must exist.
 */
void Verify(WorkspaceVolume& directory, const Versions& ids, bool two) {
    std::vector<std::string> names;
    STRATA_OK(directory.ListWorkspaces(names));
    STRATA_CHECK(
        names ==
        (two ? std::vector<std::string>{"peer", "stay"} : std::vector<std::string>{"stay"}));
    Workspace work;
    Bytes     bytes;
    STRATA_OK(work.Open(directory, "stay"));
    STRATA_OK(work.VerifyStorage());
    std::vector<Snapshot> versions;
    STRATA_OK(work.GetVersions(versions));
    STRATA_CHECK(versions.size() == 2);
    bool initial = false, edited = false;
    for (const auto& snapshot : versions) {
        initial |= snapshot.version_ == ids[0] && snapshot.label_ == "initial";
        edited |= snapshot.version_ == ids[1] && snapshot.label_ == "edited";
    }
    STRATA_CHECK(initial && edited);
    /*
     * Check complete directory listings as well as bytes. A correct payload
     * must not mask a stale name, a resurrected entry or a wrong revision.
     */
    STRATA_OK(work.List("/", names));
    STRATA_CHECK(names == std::vector<std::string>{"live"});
    STRATA_OK(work.At(ids[0]).List("/", names));
    STRATA_CHECK(names == std::vector<std::string>({"gone", "old"}));
    STRATA_OK(work.At(ids[1]).List("/", names));
    STRATA_CHECK(names == std::vector<std::string>{"live"});
    Version old, live, latest;
    STRATA_OK(work.At(ids[0]).Stat("/old", old));
    STRATA_OK(work.At(ids[1]).Stat("/live", latest));
    STRATA_OK(work.Stat("/live", live));
    STRATA_CHECK(
        old.size_ == static_cast<Id>(original.size()) &&
        live.size_ == static_cast<Id>(replacement.size()) && live.size_ == latest.size_);
    STRATA_CHECK(
        live.identity_ && live.identity_ == old.identity_ && live.identity_ == latest.identity_ &&
        live.mode_ == latest.mode_ && live.version_ == latest.version_ &&
        live.time_ == latest.time_);
    std::vector<Branch> branches;
    STRATA_OK(work.ListBranches(branches));
    STRATA_CHECK(branches.size() == 2);
    Branch branch;
    STRATA_OK(work.GetBranch("archive", branch));
    STRATA_CHECK(branch.head_ == ids[0] && !branch.active_);
    STRATA_OK(work.GetBranch("main", branch));
    STRATA_CHECK(branch.head_ == ids[1] && branch.active_);
    STRATA_OK(work.ReadFile("/live", bytes));
    STRATA_CHECK(bytes == replacement);
    STRATA_CHECK(work.ReadFile("/gone", bytes) == Status::NOT_FOUND);
    STRATA_CHECK(work.ReadFile("/old", bytes) == Status::NOT_FOUND);
    STRATA_OK(work.At(ids[0]).ReadFile("/old", bytes));
    STRATA_CHECK(bytes == original);
    STRATA_OK(work.At(ids[0]).ReadFile("/gone", bytes));
    STRATA_CHECK(bytes == Bytes({'p', 'i', 'n', 'n', 'e', 'd'}));
    STRATA_OK(work.At(ids[1]).ReadFile("/live", bytes));
    STRATA_CHECK(bytes == replacement);
    STRATA_CHECK(work.At(ids[1]).ReadFile("/gone", bytes) == Status::NOT_FOUND);
    if (two) {
        Workspace peer;
        STRATA_OK(peer.Open(directory, "peer"));
        STRATA_OK(peer.List("/", names));
        STRATA_CHECK(names == std::vector<std::string>{"live"});
        STRATA_OK(peer.ReadFile("/live", bytes));
        STRATA_CHECK(bytes == original);
        STRATA_OK(peer.VerifyStorage());
    }
}

/**
 * @brief Run the real host transfer with optional interruption and live descriptors.
 * @param path One disposable copy.
 * @param job Selected execution path.
 * @param event Native boundary or minus one to calibrate.
 * @param ordinal One-based native occurrence.
 * @param descriptor Pipe for the cut or trace notification.
 */
void Writer(const Path& path, unsigned job, int event, int ordinal, int descriptor) {
    STRATA_CHECK(::dup2(descriptor, STDOUT_FILENO) == STDOUT_FILENO);
    ::close(descriptor);
    char point[48];
    std::snprintf(point, sizeof(point), "%d,%d", event, ordinal);
    STRATA_CHECK(::setenv("STRATA_RECEIPT_POINT", point, 1) == 0);
    ReceiptInstall(StrataVfs());
    WorkspaceVolume directory;
    STRATA_OK(directory.Open(path));
    Workspace work;
    if (job == 2) {
        STRATA_OK(work.Open(directory, "stay"));
        Bytes bytes;
        STRATA_OK(work.ReadFile("/live", bytes));
        STRATA_CHECK(bytes == replacement);
    }
    ReceiptArm();
    bool more = false;
    if (job == 1 || job == 2) {
        STRATA_OK(directory.TriggerMaintenance());
        STRATA_OK(directory.WaitForMaintenance(&more));
    } else {
        STRATA_OK(directory.Compact(more));
        if (job == 3) {
            STRATA_CHECK(more);
            STRATA_OK(directory.Compact(more));
        }
    }
    STRATA_CHECK(!more);
    ReceiptReport();
    if (event == -1) {
        std::_Exit(0);
    }
    for (;;) {
        ::pause();
    }
}

/**
 * @brief Interrupt one isolated child and validate its recovered state in the parent.
 * @param seed Closed seed file.
 * @param ids Expected historical revisions.
 * @param job Selected execution path.
 * @param event Zero-based cut type, nine for confirmed completion, minus one to calibrate.
 * @param ordinal One-based occurrence of the selected event.
 * @param counts Output native boundary counts for calibration.
 * @param retry Resume to completion and reopen a second time.
 * @return Recovered host length before resuming, or zero for an unreached cut.
 */
std::uintmax_t Trial(
    const Path&     seed,
    const Versions& ids,
    unsigned        job,
    int             event,
    int             ordinal,
    Counts&         counts,
    bool            retry) {
    const Path target = seed.parent_path() / "subject";
#ifdef __APPLE__
    if (::clonefile(seed.c_str(), target.c_str(), 0) != 0)
#endif
    {
        std::error_code error;
        STRATA_CHECK(std::filesystem::copy_file(seed, target, error));
    }

    /*
     * The controller has no active sessions or threads while forking. Signal
     * only the child whose private pipe confirmed the requested occurrence.
     */
    int pipe[2];
    STRATA_CHECK(::pipe(pipe) == 0);
    std::fflush(stdout);
    const auto pid = ::fork();
    STRATA_CHECK(pid >= 0);
    if (!pid) {
        ::close(pipe[0]);
        Writer(target, job, event, ordinal, pipe[1]);
        std::_Exit(3);
    }
    ::close(pipe[1]);
    struct pollfd channel{pipe[0], POLLIN, 0};
    char          reply[256]{};
    const auto    received =
        ::poll(&channel, 1, 30000) > 0 ? ::read(pipe[0], reply, sizeof(reply) - 1) : -1;
    ::close(pipe[0]);
    int status = 0;
    if (event >= 0 || received <= 0) {
        STRATA_CHECK(::kill(pid, SIGKILL) == 0);
    }
    STRATA_CHECK(::waitpid(pid, &status, 0) == pid && received > 0);
    if (event >= 0) {
        STRATA_CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL);
    } else {
        STRATA_CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    }
    /*
     * The live worker can collapse a metadata checkpoint into an adjacent
     * publication. Validate even this state, but never count a missed ordinal.
     */
    const bool missed = event >= 0 && event != 9 && std::string_view(reply).starts_with("trace ");
    if (event < 0 || event == 9 || missed) {
        Counts trace{};
        STRATA_CHECK(
            std::sscanf(
                reply,
                "trace %d %d %d %d %d %d %d %d",
                &trace[0],
                &trace[1],
                &trace[2],
                &trace[3],
                &trace[4],
                &trace[5],
                &trace[6],
                &trace[7]) == 8);
        trace[8] = trace[2];
        STRATA_CHECK(trace[2] && trace[4] && trace[6]);
        if (event < 0) {
            counts = trace;
        } else if (missed) {
            STRATA_CHECK(trace[event] < ordinal);
            std::fprintf(
                stderr,
                "unreached job=%s event=%d ordinal=%d actual=%d\n",
                kJobs[job],
                event,
                ordinal,
                trace[event]);
        }
    } else {
        int reported = -1, hit = 0;
        STRATA_CHECK(
            std::sscanf(reply, "cut %d %d", &reported, &hit) == 2 && reported == event &&
            hit == ordinal);
    }

    /*
     * Read through fresh host descriptors before doing any further maintenance.
     * Extra samples continue the interrupted scan and verify a second open.
     */
    WorkspaceVolume directory;
    STRATA_OK(directory.Open(target));
    const auto size = std::filesystem::file_size(target);
    Verify(directory, ids, job == 3);
    if (retry) {
        bool more = true;
        for (unsigned n = 0; more; ++n) {
            STRATA_CHECK(n < 8);
            STRATA_OK(directory.Compact(more));
        }
        STRATA_CHECK(std::filesystem::file_size(target) < std::filesystem::file_size(seed));
        STRATA_OK(directory.Shutdown());
        STRATA_OK(directory.Open(target));
        Verify(directory, ids, job == 3);
    }
    STRATA_OK(directory.Shutdown());
    STRATA_CHECK(::unlink(target.c_str()) == 0);
    return missed ? 0 : size;
}

}

/**
 * @brief Sweep randomized event ordinals against a fixed per-shard seed.
 * @param argc Argument count.
 * @param argv Program, required number of verified kills and seed.
 * @return Zero only after every child was reaped and checked.
 */
int main(int argc, char** argv) {
    STRATA_CHECK(argc == 3);
    const auto count = std::atoi(argv[1]);
    STRATA_CHECK(count > 0 && count <= 100000);
    const auto   seed = static_cast<unsigned>(std::strtoul(argv[2], nullptr, 10));
    std::mt19937 random(seed);
    /*
     * Each shard owns a different pair of independent expected images. Older
     * saved fixtures used a single fixed pair. Neither writer changes the
     * reference after this point.
     */
    if (std::getenv("STRATA_COMPACT_SPECIMEN")) {
        original    = Image(67143, 353);
        replacement = Image(25063, 410);
    } else {
        original    = Image(65537 + seed % 52013, seed ^ 353);
        replacement = Image(8193 + seed % 30917, seed ^ 410);
    }
    char name[] = "compact-crash-XXXXXX";
    STRATA_CHECK(::mkdtemp(name) != nullptr);
    const Path       root(name);
    const std::array seeds{root / "single", root / "two"};
    const std::array ids{Seed(seeds[0], false), Seed(seeds[1], true)};
    /*
     * A saved single-hole specimen can be checked against the same reference
     * data without opening the original file, even on a failed test run.
     */
    if (const auto* saved = std::getenv("STRATA_COMPACT_SPECIMEN")) {
        const auto      copy = root / "recovered";
        std::error_code error;
        STRATA_CHECK(std::filesystem::copy_file(saved, copy, error));
        for (int attempt = 0; attempt != 2; ++attempt) {
            WorkspaceVolume directory;
            STRATA_OK(directory.Open(copy));
            Verify(directory, ids[0], false);
            STRATA_OK(directory.Shutdown());
        }
        STRATA_CHECK(::unlink(copy.c_str()) == 0);
        std::fputs("saved specimen verified twice\n", stderr);
    }
    std::array<Counts, 4> counts{};
    for (unsigned job = 0; job < counts.size(); ++job) {
        const auto index = job == 3;
        Trial(seeds[index], ids[index], job, -1, 0, counts[job], true);
    }
    /*
     * Negative controls corrupt only the parent's independent expectation
     * after calibration. The first real cut must fail at the byte comparison.
     */
    if (const auto* control = std::getenv("STRATA_COMPACT_CONTROL")) {
        const std::string_view mode(control);
        STRATA_CHECK(count == 1 && (mode == "history" || mode == "live"));
        auto& expected = mode == "history" ? original : replacement;
        expected[expected.size() / 2] ^= 1;
    }
    std::puts("trial,job,event,ordinal,available,host_length,resumed");
    for (int i = 0; i < count; ++i) {
        const auto job       = i % 10 == 9 ? 3U : static_cast<unsigned>(i % 10) / 3;
        const auto index     = job == 3;
        const int  event     = random() % 10;
        const int  available = event == 9 ? 1 : counts[job][event];
        STRATA_CHECK(available > 0);
        const int      ordinal = 1 + random() % available;
        const bool     retry   = i % 37 == 0;
        std::uintmax_t size    = 0;
        for (int attempt = 0; !size && attempt < 5; ++attempt) {
            size = Trial(seeds[index], ids[index], job, event, ordinal, counts[job], retry);
        }
        STRATA_CHECK(size > 0);
        std::printf(
            "%d,%s,%d,%d,%d,%llu,%d\n",
            i,
            kJobs[job],
            event,
            ordinal,
            available,
            static_cast<unsigned long long>(size),
            retry);
    }
    STRATA_CHECK(::unlink(seeds[0].c_str()) == 0 && ::unlink(seeds[1].c_str()) == 0);
    STRATA_CHECK(::rmdir(name) == 0);
}
