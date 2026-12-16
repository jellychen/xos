/**
 * @file compact-history.cc
 * @brief Test interrupted logical retirement and physical moves with retained versions.
 */

#include "receipt-io.h"

#include <components/strata/fs/database/storage.h>
#include <components/strata/fs/dev-cxx.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <random>

namespace {

using namespace XOS::Strata;
using Dev::Status;
using Dev::Workspace;
using Dev::WorkspaceVolume;
using Bytes = std::vector<unsigned char>;
using Id    = std::int64_t;

/**
 * @brief Keep verification enabled in release builds.
 * @param valid Required property of the recovered database or child protocol.
 * @param line Location of the failed assertion.
 */
void Check(bool valid, int line) {
    if (!valid) {
        std::fprintf(stderr, "compact-history:%d errno=%d\n", line, errno);
        std::_Exit(2);
    }
}

#define STRATA_CHECK(expr) Check((expr), __LINE__)
#define STRATA_OK(expr) STRATA_CHECK((expr) == Status::SUCCESS)

/**
 * @brief Build a reference string independently in the writer and both recovery passes.
 * @param size Logical file length.
 * @return Reproducible bytes with a non-aligned last page.
 */
Bytes Image(unsigned size) {
    Bytes        data(size);
    std::mt19937 random(size);
    std::generate(data.begin(), data.end(), [&] { return static_cast<unsigned char>(random()); });
    return data;
}

const auto kContent = Image((1 << 20) + 11);
const auto kPeer    = Image(17531);
const auto kAdded   = Image(13647);

/**
 * @brief Retire data that spans many leaf groups with an older physical slot free.
 * @param directory Empty physical volume.
 * @param source Output workspace with a partially reclaimable history.
 * @param peer Independent live sibling with a conflicting path.
 * @param options Explicit, non-timed maintenance settings.
 * @param first Older retained revision.
 * @param second Newer retained revision.
 */
void Prepare(
    WorkspaceVolume& directory,
    Workspace&       source,
    Workspace&       peer,
    const Options&   options,
    Id&              first,
    Id&              second) {
    Id expired = 0;
    STRATA_OK(directory.CreateWorkspace("removed", options));
    STRATA_OK(source.Create(directory, "main", options));
    STRATA_OK(source.WriteFile("/bulk", Image(12 << 20)));
    STRATA_OK(source.WriteFile("/keep", kContent));
    STRATA_OK(source.CreateVersion(expired));
    STRATA_OK(source.RemoveFile("/bulk"));
    STRATA_OK(source.CreateVersion(first));
    STRATA_OK(source.Rename("/keep", "/active"));
    STRATA_OK(source.WriteFile("/added", kAdded));
    STRATA_OK(source.CreateVersion(second));
    STRATA_OK(peer.Create(directory, "peer", options));
    STRATA_OK(peer.WriteFile("/active", kPeer));
    STRATA_OK(peer.Flush());
    STRATA_OK(directory.DeleteWorkspace("removed"));
    STRATA_OK(source.SetRetention(2));
}

/**
 * @brief Resume both kinds of compaction without assuming a saved cursor.
 * @param directory Physical file to shrink.
 * @param source Workspace with pending logical deallocations and live data.
 * @return Number of synchronous logical stages required.
 */
unsigned Drain(WorkspaceVolume& directory, Workspace& source) {
    unsigned steps = 0;
    bool     more  = true;
    while (more) {
        STRATA_CHECK(++steps <= 128);
        STRATA_OK(source.Compact(more));
    }
    more = true;
    for (unsigned count = 0; more; ++count) {
        STRATA_CHECK(count < 128);
        STRATA_OK(directory.Compact(more));
    }
    return steps;
}

/**
 * @brief Compare the current tree, sibling and each historical byte string.
 * @param source Recovered workspace.
 * @param peer Live sibling with independent content.
 * @param first Revision preceding the rename.
 * @param second Current revision.
 */
void Verify(Workspace& source, Workspace& peer, Id first, Id second) {
    Bytes                 actual;
    std::vector<Snapshot> history;
    STRATA_OK(source.VerifyStorage());
    STRATA_OK(peer.VerifyStorage());
    STRATA_OK(source.GetVersions(history));
    STRATA_CHECK(history.size() == 2);
    STRATA_CHECK(source.ReadFile("/bulk", actual) == Status::NOT_FOUND);
    STRATA_CHECK(source.ReadFile("/keep", actual) == Status::NOT_FOUND);
    STRATA_OK(source.ReadFile("/active", actual));
    STRATA_CHECK(actual == kContent);
    STRATA_OK(source.ReadFile("/added", actual));
    STRATA_CHECK(actual == kAdded);
    STRATA_OK(source.At(first).ReadFile("/keep", actual));
    STRATA_CHECK(actual == kContent);
    STRATA_CHECK(source.At(first).ReadFile("/active", actual) == Status::NOT_FOUND);
    STRATA_CHECK(source.At(first).ReadFile("/added", actual) == Status::NOT_FOUND);
    STRATA_CHECK(source.At(first).ReadFile("/bulk", actual) == Status::NOT_FOUND);
    STRATA_OK(source.At(second).ReadFile("/active", actual));
    STRATA_CHECK(actual == kContent);
    STRATA_OK(source.At(second).ReadFile("/added", actual));
    STRATA_CHECK(actual == kAdded);
    STRATA_OK(peer.ReadFile("/active", actual));
    STRATA_CHECK(actual == kPeer);
}

}

/**
 * @brief Use the common receipt protocol to cut at calibrated native calls.
 * @param argc Argument count.
 * @param argv Mode, isolated directory and two confirmed revision IDs for readers.
 * @return Zero after both cold opens and reversible checkout succeed.
 */
int main(int argc, char** argv) {
    STRATA_CHECK(argc == 3 || argc == 5);
    const auto path = std::filesystem::path(argv[2]) / "history";
    Options    options;
    options.page_size_             = 4096;
    options.block_size_            = 16 << 20;
    options.compression_           = 0;
    options.gc_interval_ms_        = 0;
    options.writeback_interval_ms_ = 0;
    if (argc == 3) {
        STRATA_CHECK(std::string_view(argv[1]) == "write");
        ReceiptInstall(StrataVfs());
        WorkspaceVolume directory;
        Workspace       source, peer;
        Id              first = 0, second = 0;
        STRATA_OK(directory.Open(path, 0, 0, 0));
        Prepare(directory, source, peer, options, first, second);
        std::printf(
            "ready %lld %lld\n", static_cast<long long>(first), static_cast<long long>(second));
        std::fflush(stdout);
        STRATA_CHECK(std::getchar() == 'g');
        ReceiptArm();
        STRATA_CHECK(Drain(directory, source) > 10);
        ReceiptReport();
        return 0;
    }

    STRATA_CHECK(std::string_view(argv[1]) == "read");
    const Id first = std::atoll(argv[3]), second = std::atoll(argv[4]);
    for (int round = 0; round < 2; ++round) {
        WorkspaceVolume directory;
        Workspace       source, peer;
        STRATA_OK(directory.Open(path, 0, 0, 0));
        STRATA_OK(source.Open(directory, "main", options));
        STRATA_OK(peer.Open(directory, "peer", options));
        Verify(source, peer, first, second);
        if (!round) {
            Drain(directory, source);
            Space space;
            STRATA_OK(source.GetUsage(space));
            if (space.holes_ || std::filesystem::file_size(path) >= (6 << 20)) {
                std::fprintf(
                    stderr,
                    "holes=%lld length=%llu payload=%lld\n",
                    static_cast<long long>(space.holes_),
                    static_cast<unsigned long long>(std::filesystem::file_size(path)),
                    static_cast<long long>(space.payload_));
                std::fprintf(
                    stderr,
                    "logical=%lld end=%lld log=%lld pages=%lld reusable=%lld\n",
                    static_cast<long long>(space.volume_),
                    static_cast<long long>(space.content_end_),
                    static_cast<long long>(space.metadata_log_),
                    static_cast<long long>(space.metadata_pages_),
                    static_cast<long long>(space.reusable_));
                STRATA_CHECK(false);
            }
            Bytes bytes;
            STRATA_OK(source.Rollback(first));
            STRATA_OK(source.ReadFile("/keep", bytes));
            STRATA_CHECK(bytes == kContent);
            STRATA_CHECK(source.ReadFile("/added", bytes) == Status::NOT_FOUND);
            STRATA_CHECK(source.ReadFile("/active", bytes) == Status::NOT_FOUND);
            STRATA_OK(source.Rollback(second));
            Verify(source, peer, first, second);
        }
        STRATA_OK(source.Shutdown());
        STRATA_OK(peer.Shutdown());
        STRATA_OK(directory.Shutdown());
    }
    std::puts("old");
}
