/**
 * @file compact-read.cc
 * @brief Require verified foreground reads to finish during both physical commit barriers.
 */

#include <components/strata/fs/database/storage.h>
#include <components/strata/fs/dev-cxx.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <semaphore>
#include <thread>

namespace {

using namespace XOS::Strata;
using Dev::Status;
using Dev::Workspace;
using Bytes = std::vector<unsigned char>;
using namespace std::chrono_literals;

/**
 * @brief Native callbacks for one scratch host. Only the test process installs this table.
 */
decltype(sqlite3_vfs::xOpen) openHost = nullptr;
const sqlite3_io_methods*    methods  = nullptr;
sqlite3_io_methods           intercepted{};

/**
 * @brief Each sync hands off to the checking thread and waits for its byte comparisons.
 */
std::counting_semaphore<8> paused(0), verified(0);
std::atomic<unsigned>      barriers{0}, stalled{0};
std::atomic<bool>          armed{false};
thread_local unsigned      reads = 0;

/**
 * @brief Keep all assertions active in release builds.
 * @param success Required condition.
 * @param line Source location of the rejected sample.
 */
void Check(bool success, int line) {
    if (!success) {
        std::fprintf(stderr, "compact-read:%d errno=%d\n", line, errno);
        std::_Exit(2);
    }
}

#define STRATA_CHECK(expr) Check((expr), __LINE__)
#define STRATA_OK(call) STRATA_CHECK((call) == Status::SUCCESS)

/**
 * @brief Intercept only the physical file in this isolated test.
 * @param vfs Registration owning the host.
 * @param name Absolute physical file name.
 * @param file Host descriptor to initialize.
 * @param flags Native open flags.
 * @param actual Effective flags from the host.
 * @return Native open status.
 */
int Open(sqlite3_vfs* vfs, const char* name, sqlite3_file* file, int flags, int* actual) {
    const auto result = openHost(vfs, name, file, flags, actual);
    if (result != SQLITE_OK) {
        return result;
    }
    methods           = file->pMethods;
    intercepted       = *methods;
    intercepted.xRead = [](sqlite3_file* host, void* out, int count, sqlite3_int64 offset) {
        ++reads;
        return methods->xRead(host, out, count, offset);
    };
    intercepted.xSync = [](sqlite3_file* host, int mode) {
        if (armed.load(std::memory_order_acquire)) {
            ++barriers;
            paused.release();
            if (!verified.try_acquire_for(1500ms)) {
                ++stalled;
            }
        }
        return methods->xSync(host, mode);
    };
    file->pMethods = &intercepted;
    return result;
}

/**
 * @brief Generate a repeatable, incompressible, non-aligned image.
 * @param size Logical bytes.
 * @return Exact external reference.
 */
Bytes Image(unsigned size) {
    Bytes        data(size);
    std::mt19937 random(size);
    std::generate(data.begin(), data.end(), [&] { return static_cast<unsigned char>(random()); });
    return data;
}

/**
 * @brief Exercise two distinct histories and a sibling, bypassing decoded file caches.
 * @param source Live workspace whose extent is being relocated.
 * @param peer Second independent workspace in the same physical volume.
 * @param version Snapshot before replacement.
 * @param current Expected active image.
 * @param old Expected immutable revision.
 * @param sibling Independent file at the same virtual path.
 */
void Verify(
    Workspace&   source,
    Workspace&   peer,
    std::int64_t version,
    const Bytes& current,
    const Bytes& old,
    const Bytes& sibling) {
    Bytes bytes;
    auto  previous = reads;
    STRATA_OK(source.ReadFile("/same", bytes));
    STRATA_CHECK(bytes == current && reads > previous);
    previous = reads;
    STRATA_OK(source.At(version).ReadFile("/same", bytes));
    STRATA_CHECK(bytes == old && reads > previous);
    previous = reads;
    STRATA_OK(peer.ReadFile("/same", bytes));
    STRATA_CHECK(bytes == sibling && reads > previous);
}

}

/**
 * @brief Freeze the real host synchronizations and test both explicit and queued moves.
 * @return Zero only after the barriers, byte comparisons and cold reopen succeed.
 */
int main() {
    auto* vfs       = StrataVfs();
    openHost        = vfs->xOpen;
    vfs->xOpen      = Open;
    const auto path = std::filesystem::temp_directory_path() /
                      ("compact-read-" + std::to_string(std::random_device{}()));
    STRATA_CHECK(std::filesystem::create_directory(path));
    const auto old     = Image((1 << 20) + 371);
    const auto current = Image((1 << 20) + 129);
    const auto sibling = Image(89171);
    Options    options;
    options.gc_interval_ms_        = 0;
    options.writeback_interval_ms_ = 0;
    Dev::WorkspaceVolume volume;
    Workspace            source, peer;
    STRATA_OK(volume.Open(path / "volume", 0, 0, 0));
    STRATA_OK(volume.CreateWorkspace("drop", options));
    STRATA_OK(source.Create(volume, "keep", options));
    STRATA_OK(peer.Create(volume, "peer", options));
    STRATA_OK(source.WriteFile("/same", old));
    std::int64_t version = 0;
    STRATA_OK(source.CreateVersion(version, "before"));
    STRATA_OK(source.WriteFile("/same", current));
    STRATA_OK(source.Flush());
    STRATA_OK(peer.WriteFile("/same", sibling));
    STRATA_OK(peer.Flush());
    STRATA_OK(volume.DeleteWorkspace("drop"));
    Verify(source, peer, version, current, old, sibling);

    /*
     * A timeout releases only the test barrier. The writer still performs the
     * real sync, and every read must still pass the byte comparison.
     */
    const auto start  = reads;
    unsigned   slices = 0;
    bool       more   = true;
    while (more && !stalled.load()) {
        STRATA_CHECK(++slices <= 16);
        armed.store(true, std::memory_order_release);
        std::thread writer([&] {
            if (slices % 2) {
                STRATA_OK(volume.Compact(more));
            } else {
                STRATA_OK(volume.TriggerMaintenance());
                STRATA_OK(volume.WaitForMaintenance(&more));
            }
        });
        for (int cycle = 0; cycle < 2; ++cycle) {
            STRATA_CHECK(paused.try_acquire_for(5s));
            Verify(source, peer, version, current, old, sibling);
            verified.release();
        }
        writer.join();
        armed.store(false, std::memory_order_release);
        Verify(source, peer, version, current, old, sibling);
    }
    const auto transfers = reads - start;
    STRATA_OK(source.Shutdown());
    STRATA_OK(peer.Shutdown());
    STRATA_OK(volume.Shutdown());
    Workspace reopened, other;
    STRATA_OK(volume.Open(path / "volume", 0, 0, 0));
    STRATA_OK(reopened.Open(volume, "keep", options));
    STRATA_OK(other.Open(volume, "peer", options));
    Verify(reopened, other, version, current, old, sibling);
    STRATA_OK(reopened.VerifyStorage());
    STRATA_OK(other.VerifyStorage());
    STRATA_OK(reopened.Shutdown());
    STRATA_OK(other.Shutdown());
    STRATA_OK(volume.Shutdown());
    vfs->xOpen = openHost;
    STRATA_CHECK(std::filesystem::remove_all(path) > 0);
    std::printf(
        "slices=%u barriers=%u stalled=%u transfers=%u verified=pass\n",
        slices,
        barriers.load(),
        stalled.load(),
        transfers);
    return stalled.load() || slices < 2 || barriers.load() != 2 * slices ? 1 : 0;
}
