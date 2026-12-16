/**
 * @file reclaim-space.cc
 * @brief Measure physical allocation separately from logical holes and retained snapshots.
 */

#include "workspace-fixture.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <thread>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {

using namespace XOS::Strata;
using Dev::Status;
using Dev::Workspace;
using Bytes = std::vector<unsigned char>;
using Path  = std::filesystem::path;
using Id    = std::int64_t;

/**
 * @brief Stop publishing samples if either the host or the stored model is inconsistent.
 * @param expected Required condition.
 * @param line Call site.
 */
void Require(bool expected, int line) {
    if (!expected) {
        std::fprintf(stderr, "reclaim-space:%d errno=%d\n", line, errno);
        std::abort();
    }
}

#define STRATA_CHECK(expr) Require((expr), __LINE__)

/**
 * @brief Generate deterministic pages unlikely to compress or deduplicate.
 * @param size Number of MiB.
 * @param seed Independent stream for each file.
 * @return File bytes.
 */
Bytes Generate(unsigned size, unsigned seed) {
    Bytes        bytes(size << 20);
    std::mt19937 random(seed);
    for (std::size_t i = 0; i < bytes.size(); i += sizeof(std::uint32_t)) {
        const std::uint32_t word = random();
        std::memcpy(bytes.data() + i, &word, sizeof(word));
    }
    return bytes;
}

/**
 * @brief Print physical host counters alongside the selected child workspace.
 * @param path Private container file.
 * @param scenario Allocation order.
 * @param step Last completed operation.
 * @param work Selected workspace or null for a closed stream.
 * @param passes Completed GC requests since pruning.
 */
void Measure(
    const Path& path,
    const char* scenario,
    const char* step,
    Workspace*  work,
    unsigned    passes = 0) {
    Space space;
    if (work) {
        STRATA_CHECK(work->GetUsage(space) == Status::SUCCESS);
    }
    struct stat host{};
    STRATA_CHECK(::stat(path.c_str(), &host) == 0);
    std::printf(
        "%s,%s,%u,%lld,%lld,%lld,%lld,%lld,%lld,%lld,%lld\n",
        scenario,
        step,
        passes,
        static_cast<long long>(host.st_size),
        static_cast<long long>(host.st_blocks) * 512,
        static_cast<long long>(space.payload_),
        static_cast<long long>(space.holes_),
        static_cast<long long>(space.reusable_),
        static_cast<long long>(space.content_end_),
        static_cast<long long>(space.metadata_pages_),
        static_cast<long long>(space.metadata_log_));
}

/**
 * @brief Verify both the active and surviving historical copies.
 * @param work Reopened or compacted workspace.
 * @param version Only retained snapshot.
 * @param keep Reference bytes.
 */
void Verify(Workspace& work, Id version, const Bytes& keep) {
    std::vector<Snapshot> versions;
    Bytes                 actual;
    STRATA_CHECK(work.VerifyStorage() == Status::SUCCESS);
    STRATA_CHECK(
        work.GetVersions(versions) == Status::SUCCESS && versions.size() == 1 &&
        versions.front().version_ == version);
    STRATA_CHECK(work.ReadFile("/bulk", actual) == Status::NOT_FOUND);
    STRATA_CHECK(work.ReadFile("/keep", actual) == Status::SUCCESS && actual == keep);
    STRATA_CHECK(work.At(version).ReadFile("/keep", actual) == Status::SUCCESS && actual == keep);
}

/**
 * @brief Keep a deleted file pinned, expire it and measure both bounded and full reclamation.
 * @param path Fresh file.
 * @param bulk Bytes to retire.
 * @param keep Bytes retained after collection.
 * @param middle Allocate the large file before the smaller live file.
 */
void Within(const Path& path, const Bytes& bulk, const Bytes& keep, bool middle) {
    const auto       scenario = middle ? "middle" : "tail";
    WorkspaceFixture session;
    Workspace        work;
    Id               first = 0, last = 0;
    STRATA_CHECK(session.Open(work, path, {}, true) == Status::SUCCESS);
    STRATA_CHECK(
        work.WriteFile(middle ? "/bulk" : "/keep", middle ? bulk : keep) == Status::SUCCESS);
    STRATA_CHECK(
        work.WriteFile(middle ? "/keep" : "/bulk", middle ? keep : bulk) == Status::SUCCESS);
    STRATA_CHECK(work.CreateVersion(first, "initial") == Status::SUCCESS);
    STRATA_CHECK(work.Flush() == Status::SUCCESS);
    Measure(path, scenario, "initial", &work);

    STRATA_CHECK(work.RemoveFile("/bulk") == Status::SUCCESS);
    STRATA_CHECK(work.CreateVersion(last, "removed") == Status::SUCCESS && last != first);
    STRATA_CHECK(work.Flush() == Status::SUCCESS);
    STRATA_CHECK(work.TriggerGc() == Status::SUCCESS && work.WaitForGc() == Status::SUCCESS);
    Measure(path, scenario, "pinned", &work);
    Bytes actual;
    STRATA_CHECK(work.At(first).ReadFile("/bulk", actual) == Status::SUCCESS && actual == bulk);

    STRATA_CHECK(work.SetRetention(1) == Status::SUCCESS);
    STRATA_CHECK(work.Flush() == Status::SUCCESS);
    STRATA_CHECK(work.At(first).ReadFile("/bulk", actual) == Status::NOT_FOUND);
    Measure(path, scenario, "pruned", &work);
    bool     more   = true;
    unsigned passes = 0;
    while (more) {
        STRATA_CHECK(++passes <= 1024);
        STRATA_CHECK(work.TriggerMaintenance() == Status::SUCCESS);
        STRATA_CHECK(work.WaitForMaintenance(&more) == Status::SUCCESS);
        if (passes == 1) {
            Measure(path, scenario, "once", &work, passes);
        }
    }
    Measure(path, scenario, "drained", &work, passes);
    STRATA_CHECK(work.Reclaim() == Status::SUCCESS);
    Measure(path, scenario, "reclaimed", &work, passes);
    STRATA_CHECK(work.Compact() == Status::SUCCESS);
    Measure(path, scenario, "compacted", &work, passes);
    Verify(work, last, keep);
    STRATA_CHECK(session.Close(work) == Status::SUCCESS);

    WorkspaceFixture fresh;
    Workspace        check;
    STRATA_CHECK(fresh.Open(check, path, {}, false) == Status::SUCCESS);
    Verify(check, last, keep);
    Measure(path, scenario, "reopened", &check, passes);
    STRATA_CHECK(fresh.Close(check) == Status::SUCCESS);
    STRATA_CHECK(::unlink(path.c_str()) == 0);
}

/**
 * @brief Retire early physical blocks while keeping an unrelated later workspace alive.
 * @param path Fresh file.
 * @param bulk First workspace data and later reuse probe.
 * @param keep Second workspace data with a retained snapshot.
 */
void Between(const Path& path, const Bytes& bulk, const Bytes& keep) {
    Dev::WorkspaceVolume directory;
    Workspace            left, right;
    Id                   version = 0;
    STRATA_CHECK(directory.Open(path) == Status::SUCCESS);
    STRATA_CHECK(left.Create(directory, "left") == Status::SUCCESS);
    STRATA_CHECK(left.WriteFile("/bulk", bulk) == Status::SUCCESS);
    STRATA_CHECK(left.Shutdown() == Status::SUCCESS);
    STRATA_CHECK(right.Create(directory, "right") == Status::SUCCESS);
    STRATA_CHECK(right.WriteFile("/keep", keep) == Status::SUCCESS);
    STRATA_CHECK(right.CreateVersion(version, "keep") == Status::SUCCESS);
    STRATA_CHECK(right.Flush() == Status::SUCCESS);
    Measure(path, "between", "initial", &right);

    STRATA_CHECK(directory.DeleteWorkspace("left") == Status::SUCCESS);
    Measure(path, "between", "deleted", &right);
    /*
     * Verify a survivor through its still-open cached stream after each
     * physical move. A partial pass can leave the original high-water mark.
     */
    bool     more   = true;
    unsigned passes = 0;
    while (more) {
        STRATA_CHECK(++passes <= 256);
        STRATA_CHECK(Dev::TriggerMaintenance(directory) == Status::SUCCESS);
        STRATA_CHECK(Dev::WaitForMaintenance(directory, &more) == Status::SUCCESS);
        Verify(right, version, keep);
        if (passes == 1) {
            Measure(path, "between", "once", &right, passes);
        }
    }
    Measure(path, "between", "gc", &right, passes);
    STRATA_CHECK(std::filesystem::file_size(path) < bulk.size() / 4);
    STRATA_CHECK(right.Compact() == Status::SUCCESS);
    Measure(path, "between", "compacted", &right);
    Verify(right, version, keep);
    STRATA_CHECK(right.Shutdown() == Status::SUCCESS && directory.Shutdown() == Status::SUCCESS);

    Dev::WorkspaceVolume reopened;
    Workspace            check, replacement;
    STRATA_CHECK(reopened.Open(path) == Status::SUCCESS);
    STRATA_CHECK(check.Open(reopened, "right") == Status::SUCCESS);
    Verify(check, version, keep);
    Measure(path, "between", "reopened", &check);
    STRATA_CHECK(replacement.Create(reopened, "replacement") == Status::SUCCESS);
    STRATA_CHECK(replacement.WriteFile("/bulk", bulk) == Status::SUCCESS);
    STRATA_CHECK(replacement.Shutdown() == Status::SUCCESS);
    Measure(path, "between", "reused", &check);
    Verify(check, version, keep);
    STRATA_CHECK(reopened.DeleteWorkspace("replacement") == Status::SUCCESS);
    STRATA_CHECK(check.Shutdown() == Status::SUCCESS);
    STRATA_CHECK(reopened.DeleteWorkspace("right") == Status::SUCCESS);
    STRATA_CHECK(reopened.Shutdown() == Status::SUCCESS);
    Measure(path, "between", "empty", nullptr);
    STRATA_CHECK(::unlink(path.c_str()) == 0);
}

using Clock = std::chrono::steady_clock;
using Times = std::vector<double>;

/**
 * @brief Measure user-visible time including lock acquisition and synchronization.
 * @param start Start of the public API call.
 * @return Elapsed microseconds.
 */
double Elapsed(Clock::time_point start) {
    return std::chrono::duration<double, std::micro>(Clock::now() - start).count();
}

/**
 * @brief Record the distribution of one kind of successful call.
 * @param trial One-based trial.
 * @param path API name.
 * @param times Measured call durations in microseconds.
 */
void Report(unsigned trial, const char* path, Times& times) {
    STRATA_CHECK(!times.empty());
    std::sort(times.begin(), times.end());
    const auto at = [&](unsigned permille) { return times[(times.size() * permille - 1) / 1000]; };
    std::printf(
        "%u,%s,%zu,%.3f,%.3f,%.3f,%.3f,%zu\n",
        trial,
        path,
        times.size(),
        at(500),
        at(990),
        at(999),
        times.back(),
        static_cast<std::size_t>(
            times.end() - std::lower_bound(times.begin(), times.end(), 10000.0)));
}

/**
 * @brief Sample uncached verified reads while the scheduler fills physical gaps.
 * @param root Empty private test directory.
 * @param trial One-based trial.
 * @param retired Contiguous earlier data to be deleted.
 * @param content Independent later payload which must survive every move.
 */
void Latency(const Path& root, unsigned trial, const Bytes& retired, const Bytes& content) {
    const auto           path = root / std::to_string(trial);
    Dev::WorkspaceVolume directory;
    Workspace            removed, target, peer;
    Options              options;
    options.gc_interval_ms_        = 0;
    options.writeback_interval_ms_ = 0;
    STRATA_CHECK(directory.Open(path, 0, 0, 0) == Status::SUCCESS);
    STRATA_CHECK(removed.Create(directory, "first", options) == Status::SUCCESS);
    STRATA_CHECK(removed.WriteFile("/file", retired) == Status::SUCCESS);
    STRATA_CHECK(removed.Shutdown() == Status::SUCCESS);
    STRATA_CHECK(target.Create(directory, "last", options) == Status::SUCCESS);
    STRATA_CHECK(target.WriteFile("/file", content) == Status::SUCCESS);
    Id snapshot = 0;
    STRATA_CHECK(target.CreateVersion(snapshot) == Status::SUCCESS);
    STRATA_CHECK(peer.Create(directory, "peer", options) == Status::SUCCESS);
    STRATA_CHECK(peer.WriteFile("/file", "peer") == Status::SUCCESS);
    STRATA_CHECK(peer.Flush() == Status::SUCCESS);
    STRATA_CHECK(directory.DeleteWorkspace("first") == Status::SUCCESS);
    const auto before = std::filesystem::file_size(path);
    const auto fd     = target.Native().Open("/file", O_RDONLY);
    STRATA_CHECK(fd >= 0);
    Times        baseline, reads, posts, waits;
    std::mt19937 random(52430 + trial);
    Bytes        buffer(4096);
    auto         read = [&](Times& samples) {
        const auto offset = random() % (content.size() - buffer.size() + 1);
        const auto start  = Clock::now();
        const auto n      = target.Native().Pread(fd, buffer.data(), buffer.size(), offset);
        samples.push_back(Elapsed(start));
        STRATA_CHECK(n == static_cast<Id>(buffer.size()));
        STRATA_CHECK(std::equal(buffer.begin(), buffer.end(), content.begin() + offset));
    };
    for (int n = 0; n < 8192; ++n) {
        read(baseline);
    }

    /*
     * Keep the data cache disabled in both phases. The reader and scheduler
     * access the same physical stream and never share writable timing arrays.
     */
    std::atomic<bool> started{false}, stop{false};
    std::thread       reader([&] {
        read(reads);
        started.store(true, std::memory_order_release);
        while (!stop.load(std::memory_order_acquire)) {
            read(reads);
        }
    });
    while (!started.load(std::memory_order_acquire)) {
        std::this_thread::yield();
    }
    const auto deadline = Clock::now() + std::chrono::seconds(60);
    bool       more     = true;
    while (more) {
        STRATA_CHECK(Clock::now() < deadline);
        const auto start = Clock::now();
        STRATA_CHECK(directory.TriggerMaintenance() == Status::SUCCESS);
        const auto queued = Clock::now();
        STRATA_CHECK(directory.WaitForMaintenance(&more) == Status::SUCCESS);
        waits.push_back(Elapsed(queued));
        posts.push_back(std::chrono::duration<double, std::micro>(queued - start).count());
        if (more) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    stop.store(true, std::memory_order_release);
    reader.join();
    STRATA_CHECK(target.Native().Close(fd) == 0);
    STRATA_CHECK(std::filesystem::file_size(path) + retired.size() * 3 / 4 < before);
    STRATA_CHECK(posts.size() >= content.size() / (1 << 20));
    STRATA_CHECK(target.VerifyStorage() == Status::SUCCESS);
    STRATA_CHECK(target.Shutdown() == Status::SUCCESS && peer.Shutdown() == Status::SUCCESS);
    STRATA_CHECK(directory.Shutdown() == Status::SUCCESS);

    Dev::WorkspaceVolume next;
    Workspace            reopened, other;
    Bytes                actual;
    STRATA_CHECK(next.Open(path) == Status::SUCCESS);
    STRATA_CHECK(reopened.Open(next, "last") == Status::SUCCESS);
    STRATA_CHECK(other.Open(next, "peer") == Status::SUCCESS);
    STRATA_CHECK(reopened.ReadFile("/file", actual) == Status::SUCCESS && actual == content);
    STRATA_CHECK(
        reopened.At(snapshot).ReadFile("/file", actual) == Status::SUCCESS && actual == content);
    STRATA_CHECK(
        other.ReadFile("/file", actual) == Status::SUCCESS &&
        actual == Bytes({'p', 'e', 'e', 'r'}));
    STRATA_CHECK(reopened.Shutdown() == Status::SUCCESS && other.Shutdown() == Status::SUCCESS);
    STRATA_CHECK(next.Shutdown() == Status::SUCCESS);
    STRATA_CHECK(::unlink(path.c_str()) == 0);
    Report(trial, "idle-read", baseline);
    Report(trial, "online-read", reads);
    Report(trial, "trigger", posts);
    Report(trial, "wait", waits);
}

}

/**
 * @brief Isolate each scenario in its own host file. Check all cleanup results.
 * @return Zero only after closed-file verification.
 */
int main() {
    char name[] = "strata-space-XXXXXX";
    STRATA_CHECK(::mkdtemp(name) != nullptr);
    const Path root(name);
    const auto bulk = Generate(64, 409);
    if (std::getenv("STRATA_TEST_COMPACT_LATENCY")) {
        const auto live = Generate(32, 977);
        std::puts("trial,operation,count,p50_us,p99_us,p999_us,max_us,at_least_10ms");
        for (unsigned trial = 1; trial <= 3; ++trial) {
            Latency(root, trial, bulk, live);
        }
        STRATA_CHECK(::rmdir(name) == 0);
        return 0;
    }
    const auto keep = Generate(1, 977);
    std::puts(
        "scenario,step,passes,host_length,host_allocated,payload,holes,reusable,"
        "content_end,metadata_pages,metadata_log");
    Within(root / "middle", bulk, keep, true);
    Within(root / "tail", bulk, keep, false);
    if (std::getenv("STRATA_TEST_WORKSPACES")) {
        Between(root / "between", bulk, keep);
    }
    STRATA_CHECK(::rmdir(name) == 0);
}
