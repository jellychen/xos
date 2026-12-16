/**
 * @file checkout.cc
 * @brief Separate publication, view selection, a direct query and the first indexed mutation.
 */

#include "backend.h"

#include "../../components/strata/fs/dev.h"
#include "../../components/strata/fs/profile.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <string>

namespace {

using namespace XOS::Strata;
using Dev::Status;

/**
 * @brief Fail the run on the first unexpected operation result.
 * @param success Whether the observed result satisfied the test.
 * @param line Source line of the check.
 */
void Check(bool success, int line) {
    if (!success) {
        std::fprintf(stderr, "Checkout line %d errno %d\n", line, errno);
        std::exit(1);
    }
}

#define STRATA_VERIFY(expression) Check((expression), __LINE__)

/**
 * @brief Measure the API call including its transaction and all synchronization.
 * @param action Operation to run once.
 * @param profile Receives thread-local logical cursor and I/O counts.
 * @return Wall time in microseconds.
 */
template <typename Action>
double Measure(const Action& action, Detail::Profile& profile) {
    using Clock             = std::chrono::steady_clock;
    Detail::current_profile = &profile;
    auto start              = Clock::now();
    action();
    auto elapsed = std::chrono::duration<double, std::micro>(Clock::now() - start).count();
    Detail::current_profile = nullptr;
    return elapsed;
}

/**
 * @brief Change a controlled number of names before capturing a second version.
 * @param path New private volume.
 * @param count Number of files added between the two versions.
 * @param journal Keep the default journal enabled.
 */
void Sample(const std::filesystem::path& path, int count, bool journal) {
    Dev::WorkspaceVolume directory;
    Volume               volume;
    Options              options = TestOptions();
    options.unsafe_no_sync_      = !journal;
    options.gc_interval_ms_      = 0;
    options.retention_           = 2;
    if (std::getenv("STRATA_TEST_WORKSPACES")) {
        STRATA_VERIFY(directory.Open(path) == Status::SUCCESS);
        STRATA_VERIFY(directory.CreateWorkspace("bench", volume, options) == Status::SUCCESS);
    } else {
        STRATA_VERIFY(volume.Attach(path, options) == 0);
    }
    STRATA_VERIFY(volume.Mkdir("/dir") == 0);
    std::int64_t before = 0, after = 0, branch = 0;
    STRATA_VERIFY(Dev::CreateVersion(volume, before, "before") == Status::SUCCESS);
    STRATA_VERIFY(volume.Batch([&](Volume& batch) {
        for (int i = 0; i < count; ++i) {
            auto name = "/dir/f" + std::to_string(i);
            int  fd   = batch.Open(name, O_CREAT | O_WRONLY);
            STRATA_VERIFY(fd >= 0 && batch.Close(fd) == 0);
        }
        return 0;
    }) == 0);

    Detail::Profile capture, select, query, mutation, expire;
    auto            create = Measure(
        [&] { STRATA_VERIFY(Dev::CreateVersion(volume, after, "after") == Status::SUCCESS); },
        capture);
    auto rollback =
        Measure([&] { STRATA_VERIFY(Dev::Rollback(volume, before) == Status::SUCCESS); }, select);
    Version info;
    auto    read =
        Measure([&] { STRATA_VERIFY(volume.Stat("/dir/f0", info) < 0 && errno == ENOENT); }, query);
    STRATA_VERIFY(Dev::CreateVersion(volume, branch) == Status::NO_CHANGES);
    auto write = Measure(
        [&] { STRATA_VERIFY(volume.Mkdir("/branch") == 0 && volume.Flush() == 0); }, mutation);
    auto rollover = Measure(
        [&] { STRATA_VERIFY(Dev::CreateVersion(volume, branch, "branch") == Status::SUCCESS); },
        expire);

    /*
     * Keep the work of both selectors independent of the modified path count.
     * Count logical calls to the embedded tree separately from the elapsed time.
     */
    STRATA_VERIFY(capture.view_operations_ <= 8 && select.view_operations_ <= 8);
    STRATA_VERIFY(expire.view_operations_ <= 12 && capture.commits_ == 1 && select.commits_ == 1);
    STRATA_VERIFY(Dev::Rollback(volume, before) == Status::NOT_FOUND);
    STRATA_VERIFY(Dev::Rollback(volume, after) == Status::SUCCESS);
    STRATA_VERIFY(volume.Stat("/dir/f" + std::to_string(count - 1), info) == 0);
    STRATA_VERIFY(volume.Stat("/branch", info) < 0 && errno == ENOENT);
    STRATA_VERIFY(Dev::Rollback(volume, branch) == Status::SUCCESS);
    STRATA_VERIFY(
        volume.Stat("/branch", info) == 0 && volume.Stat("/dir/f0", info) < 0 && errno == ENOENT);
    std::printf(
        "view %s %d %.3f %.3f %.3f %.3f %.3f %llu %llu %llu\n",
        journal ? "journal" : "workspace",
        count,
        create,
        rollback,
        read,
        write,
        rollover,
        static_cast<unsigned long long>(capture.view_operations_),
        static_cast<unsigned long long>(select.view_operations_),
        static_cast<unsigned long long>(expire.view_operations_));
}

}

/**
 * @brief Repeat every selection benchmark on clean, independent volumes.
 * @return Zero when all retained views and cursor count bounds were verified.
 */
int main() {
    std::puts(
        "view mode names capture-us rollback-us stat-us first-write-us rollover-us capture-ops "
        "rollback-ops rollover-ops");
    for (int pass = 0; pass < 7; ++pass) {
        for (int count : {1, 100, 10000}) {
            for (bool journal : {false, true}) {
#ifndef STRATA_UNSAFE_BENCH
                if (!journal) {
                    continue;
                }
#endif
                auto root = std::filesystem::temp_directory_path() /
                            ("strata-checkout-" + std::to_string(std::random_device{}()));
                STRATA_VERIFY(std::filesystem::create_directory(root));
                Sample(root / "volume", count, journal);
                STRATA_VERIFY(std::filesystem::remove_all(root) > 0);
            }
        }
    }
    return 0;
}
