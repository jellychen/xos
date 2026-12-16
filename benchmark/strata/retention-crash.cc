/**
 * @file retention-crash.cc
 * @brief Stop private writers during catalogue changes, recovery and physical reclamation.
 */

#include "backend.h"
#include "fault-injector.h"

#include <components/strata/fs/dev-cxx.h>

#include <array>
#include <cstdio>
#include <cstdlib>
#include <poll.h>
#include <random>
#include <sys/wait.h>

namespace {

using namespace XOS::Strata;
using Detail::FaultInjector;
using Detail::FaultNotice;
using Dev::Status;
using Dev::Workspace;
using Path  = std::filesystem::path;
using Id    = std::int64_t;
using Bytes = std::vector<unsigned char>;

constexpr int          kCount = 32, kFiles = 16;
constexpr std::array   kJobs{"shrink", "grow", "gc", "maintenance", "compact"};
std::array<Id, kCount> ids{};
std::array<std::array<Bytes, kFiles>, kCount> expected;
Id                                            checked = 0;

/**
 * @brief Report the precise phase on assertion failure in either process.
 * @param valid Operation outcome.
 * @param line Failed invariant.
 */
void Check(bool valid, int line) {
    if (!valid) {
        std::fprintf(stderr, "retention-crash line=%d pid=%d errno=%d\n", line, getpid(), errno);
        std::_Exit(91);
    }
}

#define STRATA_CHECK(test) Check((test), __LINE__)
#define STRATA_OK(call) STRATA_CHECK((call) == Status::SUCCESS)

/**
 * @brief Prevent a scheduled pass from finishing before the targeted worker is armed.
 * @return Ordinary LOG configuration with explicit maintenance scheduling.
 */
Options Settings() {
    auto options            = TestOptions();
    options.gc_interval_ms_ = 0;
    options.retention_      = kCount;
    return options;
}

/**
 * @brief Build a stable seed with more than one reclaim batch of historical data.
 * @param path Parent-owned closed seed.
 */
void Seed(const Path& path) {
    Workspace work;
    STRATA_OK(work.Open(path, Settings()));
    std::mt19937 sequence(12853);
    for (int i = 0; i < kCount; ++i) {
        STRATA_CHECK(work.Native().Batch([&](Volume& batch) {
            for (int j = 0; j < kFiles; ++j) {
                auto& bytes = expected[i][j];
                bytes.resize(257 + sequence() % 1024);
                for (auto& byte : bytes) {
                    byte = static_cast<unsigned char>(sequence());
                }
                const int fd = batch.Open("/n" + std::to_string(j), O_WRONLY | O_TRUNC | O_CREAT);
                STRATA_CHECK(
                    fd >= 0 &&
                    batch.Write(fd, bytes.data(), bytes.size()) == static_cast<Id>(bytes.size()));
                STRATA_CHECK(batch.Close(fd) == 0);
            }
            return 0;
        }) == 0);
        STRATA_OK(work.CreateVersion(ids[i]));
    }
    STRATA_OK(work.Shutdown());
}

/**
 * @brief Isolate one interruption phase after preparing its durable precondition.
 * @param path Fresh seed clone.
 * @param job Requested phase index.
 * @param cap Lowered limit, leaving at least 384 expired entries.
 * @param target Requested native I/O ordinal.
 * @param pipe Notification pipe.
 */
[[noreturn]] void Child(const Path& path, unsigned job, int cap, int target, int pipe) {
    FaultInjector probe;
    probe.Install(pipe, target, false);
    Workspace work;
    STRATA_OK(work.Open(path, Settings()));
    if (job) {
        STRATA_OK(work.SetRetention(cap));
        STRATA_OK(work.Flush());
    }
    probe.Arm();
    switch (job) {
    case 0: STRATA_OK(work.SetRetention(cap)); break;
    case 1: STRATA_OK(work.SetRetention(96)); break;
    case 2:
        STRATA_OK(work.TriggerGc());
        STRATA_OK(work.WaitForGc());
        break;
    case 3:
        STRATA_OK(work.TriggerMaintenance());
        STRATA_OK(work.WaitForMaintenance());
        break;
    case 4:  STRATA_OK(work.Compact()); break;
    default: std::_Exit(93);
    }
    STRATA_OK(work.Flush());
    probe.Complete();
}

/**
 * @brief Bound the wait for the child and never kill a process outside this test.
 * @param pipe Pipe exclusively owned by the current child.
 * @param child Private process id.
 * @return Event at the start or selected boundary.
 */
FaultNotice Wait(int pipe, pid_t child) {
    pollfd      request{pipe, POLLIN, 0};
    FaultNotice event;
    if (poll(&request, 1, 30000) != 1 || read(pipe, &event, sizeof(event)) != sizeof(event)) {
        kill(child, SIGKILL);
        int status = 0;
        waitpid(child, &status, 0);
        STRATA_CHECK(false);
    }
    return event;
}

/**
 * @brief Verify all survivor bytes, the exact discarded prefix, and the current limit.
 * @param work Open recovered volume.
 * @param visible Number of remaining historical images.
 */
void Verify(Workspace& work, int visible) {
    std::vector<Snapshot> catalogue;
    STRATA_OK(work.GetVersions(catalogue));
    STRATA_CHECK(catalogue.size() == static_cast<std::size_t>(visible));
    Bytes actual;
    for (int i = 0; i < kCount; ++i) {
        if (i < kCount - visible) {
            Version info;
            STRATA_CHECK(work.At(ids[i]).Stat("/n0", info) == Status::NOT_FOUND);
            continue;
        }
        STRATA_CHECK(catalogue[kCount - i - 1].version_ == ids[i]);
        for (int j = 0; j < kFiles; ++j) {
            const auto name = "/n" + std::to_string(j);
            STRATA_OK(work.At(ids[i]).ReadFile(name, actual));
            STRATA_CHECK(actual == expected[i][j]);
            checked += actual.size();
            if (i + 1 == kCount) {
                STRATA_OK(work.ReadFile(name, actual));
                STRATA_CHECK(actual == expected[i][j]);
                checked += actual.size();
            }
        }
    }
    STRATA_OK(work.VerifyStorage());
}

/**
 * @brief Confirm a real SIGKILL, recover twice and force maintenance between the two opens.
 * @param root Private directory.
 * @param trial Replay ordinal.
 * @param seed Shard seed.
 * @param random Random timing and retention policy.
 */
void Trial(const Path& root, int trial, unsigned seed, std::mt19937& random) {
    const auto path = root / "subject";
    STRATA_CHECK(std::filesystem::copy_file(root / "seed", path));
    const unsigned job    = trial % kJobs.size();
    const int      cap    = 2 + random() % 7;
    const int      target = trial % 13 == 0 ? -1 : 1 + random() % 14;
    int            pair[2];
    STRATA_CHECK(pipe(pair) == 0);
    const auto child = fork();
    STRATA_CHECK(child >= 0);
    if (!child) {
        close(pair[0]);
        Child(path, job, cap, target, pair[1]);
    }
    close(pair[1]);
    auto notice = Wait(pair[0], child);
    STRATA_CHECK(notice.event_ == 0);
    if (target < 0) {
        usleep(random() % 13000);
    } else {
        notice = Wait(pair[0], child);
    }
    STRATA_CHECK(kill(child, SIGKILL) == 0);
    int status = 0;
    STRATA_CHECK(
        waitpid(child, &status, 0) == child && WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL);
    close(pair[0]);
    const auto before    = checked;
    Id         recovered = 0;
    for (int pass = 0; pass < 2; ++pass) {
        Workspace work;
        STRATA_OK(work.Open(path, Settings()));
        Id actual = 0;
        STRATA_OK(work.GetRetention(actual));
        const auto previous = job == 0 ? kCount : cap;
        const auto after    = job == 1 ? 96 : cap;
        STRATA_CHECK(actual == after || (notice.event_ != 1 && actual == previous));
        STRATA_CHECK(!pass || actual == recovered);
        recovered = actual;
        Verify(work, job == 0 ? static_cast<int>(actual) : cap);
        if (!pass) {
            STRATA_OK(work.TriggerMaintenance());
            STRATA_OK(work.WaitForMaintenance());
        }
        STRATA_OK(work.Shutdown());
    }
    std::printf(
        "%u,%d,%s,%d,%d,%s,%d,%lld,%lld\n",
        seed,
        trial,
        kJobs[job],
        cap,
        target,
        FaultInjector::names_[notice.event_],
        notice.worker_,
        static_cast<long long>(recovered),
        static_cast<long long>(checked - before));
    if (trial % 10 == 0) {
        std::fflush(stdout);
    }
    STRATA_CHECK(std::filesystem::remove(path));
}

}

/**
 * @brief Run a fixed number of isolated retention and worker failures.
 * @param argc Argument count.
 * @param argv Trial count and reproducible random seed.
 * @return Zero after every subject has recovered successfully twice.
 */
int main(int argc, char** argv) {
    STRATA_CHECK(argc == 3);
    const int trials = std::atoi(argv[1]);
    STRATA_CHECK(trials > 0 && trials <= 100000);
    const unsigned seed = std::strtoul(argv[2], nullptr, 10);
    std::mt19937   random(seed);
    const auto     root = std::filesystem::temp_directory_path() /
                          ("strata-retention-" + std::to_string(std::random_device{}()));
    STRATA_CHECK(std::filesystem::create_directory(root));
    Seed(root / "seed");
    std::puts("seed,trial,job,cap,target,event,worker,recovered_limit,bytes");
    for (int i = 0; i < trials; ++i) {
        Trial(root, i, seed, random);
    }
    STRATA_CHECK(std::filesystem::remove_all(root) > 0);
    return 0;
}
