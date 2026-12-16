/**
 * @file recovery.cc
 * @brief Terminate a writer after each native journal or volume I/O and verify recovery.
 */

#include <components/strata/fs/dev.h>

#include "../../components/strata/fs/database/storage.h"

#include <algorithm>
#include <array>
#include <fstream>
#include <cstdio>
#include <cstdlib>
#include <random>

#ifdef _WIN32
#include <process.h>
#else
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace {

using namespace XOS::Strata;
using Bytes = std::vector<unsigned char>;

/**
 * @brief Exit codes identify a stopped writer and a completed synchronous commit.
 */
constexpr int kStopped = 71, kCommitted = 72;

/**
 * @brief Report errors without running pending destructors in a writer subprocess.
 * @param ok Required invariant.
 * @param line Source location of the check.
 */
void Check(bool ok, int line) {
    if (!ok) {
        std::fprintf(stderr, "Strata recovery failed at line %d, errno %d\n", line, errno);
        std::abort();
    }
}

#define STRATA_EXPECT(expr) Check((expr), __LINE__)

/**
 * @brief Identify operations that remove live bytes already retained by a snapshot.
 * @param name Scenario identifier or one of its numbered crash images.
 * @return True for unlink, clear and partial truncate cut sweeps.
 */
bool DestructiveEdit(std::string_view name) {
    const auto task = name.substr(0, name.find('-'));
    return task == "unlink" || task == "clear" || task == "truncate" || task == "tail";
}

/**
 * @brief Test-only native methods. Only the isolated, single-threaded child installs them.
 */
struct Trace {
    /**
     * @brief Native opener, borrowed main and journal methods and their private substitutes.
     */
    decltype(sqlite3_vfs::xOpen) open_ = nullptr;
    const sqlite3_io_methods*    native_[2]{};
    sqlite3_io_methods           hooks_[2]{};

    /**
     * @brief Negative during setup, then the number of successful calls until termination.
     */
    int remaining_ = -1;

    /**
     * @brief On the selected native write persist only its first half before exiting.
     */
    bool partial_ = false;

    /**
     * @brief On POSIX let the parent kill GC and destructive edits at the chosen I/O.
     */
    bool signal_ = false;

    /**
     * @brief Independent images of the main file and rollback journal at their last sync.
     */
    std::filesystem::path durable_;

    /**
     * @brief Capture only synchronized bytes for a second simulated restart.
     * @param stream Native main or journal stream which just completed xSync.
     */
    void Persist(sqlite3_file* stream) {
        auto path = durable_;
        if (stream->pMethods == &hooks_[1]) {
            path += "-journal";
        }
        sqlite3_int64 size   = 0;
        auto*         native = Original(stream);
        STRATA_EXPECT(native->xFileSize(stream, &size) == SQLITE_OK);
        std::ofstream           output(path, std::ios::binary | std::ios::trunc);
        std::array<char, 65536> bytes;
        for (sqlite3_int64 offset = 0; offset < size;) {
            int count = static_cast<int>(std::min<sqlite3_int64>(bytes.size(), size - offset));
            STRATA_EXPECT(native->xRead(stream, bytes.data(), count, offset) == SQLITE_OK);
            output.write(bytes.data(), count);
            offset += count;
        }
        output.close();
        STRATA_EXPECT(output.good());
    }

    /**
     * @brief Recover the original native methods for this handle.
     * @param file Main or journal handle.
     * @return Borrowed native function table.
     */
    const sqlite3_io_methods* Original(sqlite3_file* file) const {
        return native_[file->pMethods == &hooks_[1]];
    }

    /**
     * @brief Exit without any destructor, rollback, close or follow-up sync.
     * @param status Actual native I/O result.
     * @return Original SQLite status if this is not the selected boundary.
     */
    int Step(int status) {
        STRATA_EXPECT(status == SQLITE_OK);
        if (remaining_ > 0 && --remaining_ == 0) {
#ifndef _WIN32
            if (signal_) {
                /*
                 * The parent observes this exact boundary before issuing SIGKILL.
                 * Never race a process-local abort against delivery to a worker thread.
                 */
                STRATA_EXPECT(raise(SIGSTOP) == 0);
                std::_Exit(127);
            }
#endif
            std::_Exit(kStopped);
        }
        return status;
    }
};

/**
 * @brief Per-process instrumentation, never linked into the Strata library.
 */
Trace trace;

/**
 * @brief Intercept only native disk mutations for the private test database.
 * @param vfs Native SQLite file implementation.
 * @param name Host filename.
 * @param file Native handle supplied by SQLite.
 * @param flags File type and requested access mode.
 * @param actual Receives the effective access mode.
 * @return SQLite open result.
 */
int Observe(sqlite3_vfs* vfs, const char* name, sqlite3_file* file, int flags, int* actual) {
    int result = trace.open_(vfs, name, file, flags, actual);
    if (result || !(flags & (SQLITE_OPEN_MAIN_DB | SQLITE_OPEN_MAIN_JOURNAL))) {
        return result;
    }

    /*
     * Count content, metadata, journal writes, disk barriers and journal invalidation.
     * Read-only calls retain the native implementation and do not affect numbering.
     */
    const int index      = (flags & SQLITE_OPEN_MAIN_JOURNAL) != 0;
    trace.native_[index] = file->pMethods;
    auto& hooks          = trace.hooks_[index];
    hooks                = *file->pMethods;
    hooks.xWrite = [](sqlite3_file* stream, const void* data, int count, sqlite3_int64 offset) {
        const int length = trace.partial_ && trace.remaining_ == 1 && count > 1 ? count / 2 : count;
        return trace.Step(trace.Original(stream)->xWrite(stream, data, length, offset));
    };
    hooks.xSync = [](sqlite3_file* stream, int mode) {
        auto status = trace.Original(stream)->xSync(stream, mode);
        if (status == SQLITE_OK && !trace.partial_ && trace.remaining_ > 0) {
            trace.Persist(stream);
        }
        return trace.Step(status);
    };
    hooks.xTruncate = [](sqlite3_file* stream, sqlite3_int64 size) {
        return trace.Step(trace.Original(stream)->xTruncate(stream, size));
    };
    file->pMethods = &hooks;
    return SQLITE_OK;
}

/**
 * @brief Interrupt content, namespace, shrink or collection work at a native I/O boundary.
 * @param path Private test volume.
 * @param cut Zero stops before flush. Positive numbers select subsequent native calls.
 */
[[noreturn]] void Writer(const std::filesystem::path& path, int cut) {
    auto* vfs = StrataVfs();
    STRATA_EXPECT(vfs && vfs->xOpen);
    trace.durable_ = path;
    trace.durable_ += "-synced";
    trace.open_ = vfs->xOpen;
    vfs->xOpen  = Observe;
    Options options{.metadata_backend_ = MetadataBackend::SQLITE};
    options.log_wal_ = path.parent_path().filename() == "wal";
    if (options.log_wal_ || path.parent_path().filename() == "log") {
        options.metadata_backend_ = MetadataBackend::LOG;
    }
    options.gc_interval_ms_        = 0;
    options.reclaim_segments_      = 2;
    options.workspace_             = true;
    options.writeback_interval_ms_ = 0;
    Volume     volume;
    const auto name = path.filename().string();
    trace.partial_  = name.ends_with("-partial");
    if (name.starts_with("stream-")) {
        options.writeback_bytes_ = 65536;
    }
    if (name.starts_with("rotate-")) {
        options.metadata_checkpoint_bytes_ = 4096;
    }
    if (name.starts_with("replay-") || name.starts_with("repair-")) {
        if (!cut) {
            std::_Exit(kStopped);
        }
        trace.remaining_ = cut;
        STRATA_EXPECT(volume.Attach(path, options) == 0);
        std::_Exit(kCommitted);
    }
    STRATA_EXPECT(volume.Attach(path, options) == 0);
    trace.remaining_ = cut;
#ifndef STRATA_NO_HISTORY
    if (DestructiveEdit(name)) {
        if (!cut) {
            std::_Exit(kStopped);
        }
        trace.signal_ = true;
        if (name.starts_with("unlink-")) {
            STRATA_EXPECT(volume.Unlink("/data") == 0);
        } else {
            const auto size = name.starts_with("clear-")  ? 0
                              : name.starts_with("tail-") ? 196608 - 4096
                                                          : 65537;
            STRATA_EXPECT(volume.Truncate("/data", size) == 0);
        }
        STRATA_EXPECT(volume.Flush() == 0);
        std::_Exit(kCommitted);
    }
    if (name.starts_with("capture-") || name.starts_with("rollback-") ||
        name.starts_with("fork-") || name.starts_with("prune-")) {
        if (!cut) {
            std::_Exit(kStopped);
        }
        std::vector<Snapshot> versions;
        STRATA_EXPECT(volume.Snapshots(versions) == 0 && !versions.empty());
        if (name.starts_with("capture-")) {
            std::int64_t next = 0;
            STRATA_EXPECT(volume.CreateSnapshot(next, "new") == 0);
        } else if (name.starts_with("rollback-")) {
            STRATA_EXPECT(volume.Rollback(versions.back().version_) == 0);
        } else if (name.starts_with("prune-")) {
            STRATA_EXPECT(volume.SetRetention(1) == 0);
        } else {
            /*
             * The first mutation rebuilds the writable indexes for a persisted
             * older selection. The rename and data edit form a second atomic step.
             */
            STRATA_EXPECT(volume.Batch([](Volume& batch) {
                STRATA_EXPECT(batch.Rename("/data", "/branch") == 0);
                auto fd = batch.Open("/branch", O_RDWR);
                STRATA_EXPECT(fd >= 0 && batch.Pwrite(fd, "fork", 4, 65534) == 4);
                return batch.Close(fd);
            }) == 0);
        }
        std::_Exit(kCommitted);
    }
#endif
    if (name.starts_with("checkpoint-")) {
        if (!cut) {
            std::_Exit(kStopped);
        }
        STRATA_EXPECT(volume.Reclaim() == 0 && volume.Reclaim() == 0);
    } else if (name.starts_with("gc-")) {
        if (!cut) {
            std::_Exit(kStopped);
        }
        /*
         * Interrupt both initial relocation and a follow-up pass resuming detached links.
         */
        trace.signal_ = true;
        if (options.log_wal_) {
            STRATA_EXPECT(volume.Mkdir("/queued") == 0);
        }
        for (int pass = 0; pass < 2; ++pass) {
            STRATA_EXPECT(volume.TriggerMaintenance() == 0 && volume.WaitForMaintenance() == 0);
        }
    } else if (name.starts_with("stream-")) {
        /*
         * A prepared prefix may reach the host before the final pages. Kill
         * the writer at each observed boundary, including the private stage.
         */
        trace.signal_ = true;
        int   fd      = volume.Open("/stream", O_RDWR);
        Bytes left(65536, 'x'), right(65536, 'y');
        STRATA_EXPECT(fd >= 0 && volume.Write(fd, left.data(), left.size()) == 65536);
        STRATA_EXPECT(volume.Write(fd, right.data(), right.size()) == 65536);
    } else if (name.starts_with("multi-")) {
        /*
         * Mix an append spanning four pages with three overlapping writes to
         * a snapshot-protected peer. Both heads must move at one commit point.
         */
        trace.signal_ = true;
        int left      = volume.Open("/data", O_RDWR);
        int right     = volume.Open("/scratch", O_RDWR);
        STRATA_EXPECT(left >= 0 && right >= 0);
        Bytes patch(8192, 'b');
        STRATA_EXPECT(volume.Pwrite(left, patch.data(), patch.size(), 65535) == 8192);
        STRATA_EXPECT(volume.Pwrite(right, patch.data(), patch.size(), 262144) == 8192);
        STRATA_EXPECT(volume.Pwrite(left, "z", 1, 65536) == 1);
        STRATA_EXPECT(volume.Pwrite(right, patch.data(), patch.size(), 270336) == 8192);
        STRATA_EXPECT(volume.Pwrite(left, "c", 1, 131073) == 1);
    } else if (name.starts_with("zero-") || name.starts_with("shrink-")) {
        STRATA_EXPECT(volume.Truncate("/scratch", name.starts_with("zero-") ? 0 : 65537) == 0);
    } else if (name.starts_with("group-") || name.starts_with("rotate-")) {
        STRATA_EXPECT(volume.Mkdir("/dir") == 0);
        STRATA_EXPECT(volume.Rename("/data", "/dir/renamed") == 0);
        int fd = volume.Open("/empty", O_CREAT | O_RDWR);
        STRATA_EXPECT(fd >= 0 && volume.Close(fd) == 0);
    } else {
        int fd = volume.Open("/data", O_RDWR);
        STRATA_EXPECT(fd >= 0);
        Bytes patch(8192, 'b');
        STRATA_EXPECT(volume.Pwrite(fd, patch.data(), patch.size(), 65535) == 8192);
        STRATA_EXPECT(volume.Pwrite(fd, "z", 1, 65536) == 1);
        STRATA_EXPECT(volume.Pwrite(fd, "c", 1, 131073) == 1);
    }
    if (!cut) {
        std::_Exit(kStopped);
    }
    if (name.starts_with("shutdown-")) {
        STRATA_EXPECT(volume.Shutdown() == 0 && volume.CanExit());
    } else {
        STRATA_EXPECT(volume.Flush() == 0);
        if (name.starts_with("rotate-")) {
            STRATA_EXPECT(volume.Reclaim() == 0);
        }
    }
    std::_Exit(kCommitted);
}

/**
 * @brief Execute one child writer and wait until all native handles have been released.
 * @param executable Current binary path on Windows.
 * @param path Scratch volume cloned from the clean base.
 * @param cut Chosen I/O boundary.
 * @return Child termination code.
 */
int Run([[maybe_unused]] const char* executable, const std::filesystem::path& path, int cut) {
#ifdef _WIN32
    auto program  = std::filesystem::absolute(executable).wstring();
    auto argument = L"\"" + path.wstring() + L"\"";
    return static_cast<int>(_wspawnl(
        _P_WAIT,
        program.c_str(),
        L"strata_recovery",
        argument.c_str(),
        std::to_wstring(cut).c_str(),
        static_cast<const wchar_t*>(nullptr)));
#else
    auto program  = std::filesystem::absolute(executable);
    auto argument = std::to_string(cut);
    auto pid      = fork();
    STRATA_EXPECT(pid >= 0);
    if (!pid) {
        execl(
            program.c_str(),
            program.c_str(),
            path.c_str(),
            argument.c_str(),
            static_cast<char*>(nullptr));
        std::_Exit(127);
    }
    int status = 0;
    STRATA_EXPECT(waitpid(pid, &status, WUNTRACED) == pid);
    if (WIFSTOPPED(status)) {
        STRATA_EXPECT(
            cut &&
            (path.filename().string().starts_with("gc-") ||
             path.filename().string().starts_with("stream-") ||
             path.filename().string().starts_with("multi-") ||
             DestructiveEdit(path.filename().string())) &&
            WSTOPSIG(status) == SIGSTOP);
        STRATA_EXPECT(kill(pid, SIGKILL) == 0);
        STRATA_EXPECT(
            waitpid(pid, &status, 0) == pid && WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL);
        return kStopped;
    }
    STRATA_EXPECT(WIFEXITED(status));
    return WEXITSTATUS(status);
#endif
}

/**
 * @brief Validate a recovered view from a stopped process, sync image or interrupted write.
 * @param file Independent copy of the interrupted transaction and its journal.
 * @param task Scenario name.
 * @param cut Selected I/O step.
 * @param status Child exit status.
 * @param before Original snapshot.
 * @param after Expected content after the overlapping write.
 * @param scratch Private pages eligible for truncation.
 */
void Verify(
    const std::filesystem::path& file,
    std::string_view             task,
    int                          cut,
    int                          status,
    const Bytes&                 before,
    const Bytes&                 after,
    const Bytes&                 scratch) {
    Volume  volume;
    Options options{.metadata_backend_ = MetadataBackend::SQLITE};
    options.gc_interval_ms_   = 0;
    options.reclaim_segments_ = task == "gc" ? 8 : 2;
    Bytes      data;
    const bool wal = file.parent_path().filename() == "wal";
    if (wal || file.parent_path().filename() == "log") {
        options.metadata_backend_ = MetadataBackend::LOG;
    }
    STRATA_EXPECT(volume.Attach(file, options) == 0);
    STRATA_EXPECT(volume.VerifyStorage() == 0);
#ifndef STRATA_NO_HISTORY
    if (DestructiveEdit(task)) {
        /*
         * Only a complete old or complete new namespace is acceptable. A
         * missing path and an existing zero-length file are distinct states.
         */
        std::vector<Snapshot> versions;
        STRATA_EXPECT(volume.Snapshots(versions) == 0 && versions.size() == 1);
        const auto original = versions.front().version_;
        const auto keep = task == "truncate" ? 65537U : task == "tail" ? before.size() - 4096 : 0U;
        bool       published = false;
        if (volume.ReadFile("/data", data) < 0) {
            STRATA_EXPECT(task == "unlink" && errno == ENOENT);
            published = true;
        } else if (data != before) {
            STRATA_EXPECT(
                task != "unlink" && data.size() == keep &&
                std::equal(data.begin(), data.end(), before.begin()));
            published = true;
        }
        STRATA_EXPECT((cut || !published) && (status != kCommitted || published));

        /*
         * A committed short tail must remain zero after extension even if
         * the original full page is still reachable through a snapshot.
         */
        if (task == "tail" && published) {
            STRATA_EXPECT(volume.Truncate("/data", before.size()) == 0 && volume.Flush() == 0);
            STRATA_EXPECT(volume.ReadFile("/data", data) == 0 && data.size() == before.size());
            STRATA_EXPECT(std::equal(data.begin(), data.begin() + keep, before.begin()));
            STRATA_EXPECT(
                std::all_of(data.begin() + keep, data.end(), [](auto v) { return v == 0; }));
        }
        STRATA_EXPECT(volume.TriggerMaintenance() == 0 && volume.WaitForMaintenance() == 0);
        data.resize(before.size() + 1);
        STRATA_EXPECT(
            volume.PreadVersion("/data", original, data.data(), data.size(), 0) ==
                static_cast<std::int64_t>(before.size()) &&
            std::equal(before.begin(), before.end(), data.begin()));

        /*
         * Select the pre-mutation view, force a clean restart without a file
         * cache and read the entire file through the newly opened volume.
         */
        STRATA_EXPECT(volume.Rollback(original) == 0 && volume.Shutdown() == 0);
        Volume reopened;
        options.cache_bytes_ = 0;
        STRATA_EXPECT(reopened.Attach(file, options) == 0 && reopened.VerifyStorage() == 0);
        STRATA_EXPECT(reopened.ReadFile("/data", data) == 0 && data == before);
        return;
    }
    if (task == "capture" || task == "rollback" || task == "fork" || task == "prune") {
        /*
         * Check the persisted selector before moving it, including every retained
         * version on both sides of a rename and the exact content of the live tree.
         */
        std::vector<Snapshot> versions;
        STRATA_EXPECT(volume.Snapshots(versions) == 0 && !versions.empty() && versions.size() <= 2);
        bool published = false;
        if (task == "fork") {
            Version info;
            published = volume.Stat("/branch", info) == 0;
            STRATA_EXPECT(published || errno == ENOENT);
            STRATA_EXPECT(
                volume.Stat(published ? "/data" : "/branch", info) < 0 && errno == ENOENT);
            STRATA_EXPECT(volume.ReadFile(published ? "/branch" : "/data", data) == 0);
            auto expected = before;
            if (published) {
                std::copy_n("fork", 4, expected.data() + 65534);
            }
            STRATA_EXPECT(data == expected && versions.size() == 2);
        } else {
            STRATA_EXPECT(volume.ReadFile("/data", data) == 0);
            if (task == "rollback") {
                published = data == before;
                STRATA_EXPECT((published || data == after) && versions.size() == 2);
            } else {
                published = versions.size() == (task == "prune" ? 1U : 2U);
                STRATA_EXPECT(data == after);
            }
        }
        STRATA_EXPECT((cut || !published) && (status != kCommitted || published));
        STRATA_EXPECT(
            versions.front().label_ == (task == "capture" && !published ? "protected" : "new"));
        STRATA_EXPECT(
            versions.back().label_ == (task == "prune" && published ? "new" : "protected"));
        for (const auto& item : versions) {
            const auto& expected = item.label_ == "protected" ? before : after;
            Bytes       bytes(expected.size());
            STRATA_EXPECT(
                volume.PreadVersion("/data", item.version_, bytes.data(), bytes.size(), 0) ==
                    static_cast<std::int64_t>(bytes.size()) &&
                bytes == expected);
            Version absent;
            STRATA_EXPECT(
                volume.StatVersion("/branch", item.version_, absent) < 0 && errno == ENOENT);
            STRATA_EXPECT(
                volume.Rollback(item.version_) == 0 && volume.ReadFile("/data", data) == 0 &&
                data == expected);
        }
        return;
    }
#endif
    if (wal && task == "replay") {
        /*
         * Each interruption of recovery must preserve the entire valid prefix
         * inherited from the killed writer, even while a new root is being sealed.
         */
        STRATA_EXPECT(volume.ReadFile("/data", data) == 0 && data == after);
    } else if (wal && (task == "write" || task == "shutdown")) {
        /*
         * A WAL acknowledgement creates a distinct recoverable transaction.
         * Only exact prefixes of the three overlapping writes may be visible.
         */
        Bytes first = before;
        std::fill_n(first.begin() + 65535, 8192, 'b');
        Bytes second  = first;
        second[65536] = 'z';
        STRATA_EXPECT(volume.ReadFile("/data", data) == 0);
        STRATA_EXPECT(data == before || data == first || data == second || data == after);
        STRATA_EXPECT(status != kCommitted || data == after);
    } else if (task == "replay" || task == "checkpoint" || task == "repair") {
        STRATA_EXPECT(volume.ReadFile("/data", data) == 0 && data == before);
    } else if (task == "group" || task == "rotate") {
        Version    info;
        const bool published = volume.Stat("/dir", info) == 0;
        STRATA_EXPECT(published || errno == ENOENT);
        STRATA_EXPECT((cut || !published) && (status != kCommitted || published));
        STRATA_EXPECT(volume.ReadFile(published ? "/dir/renamed" : "/data", data) == 0);
        STRATA_EXPECT(data == before);
        STRATA_EXPECT(
            volume.Stat(published ? "/data" : "/dir/renamed", info) < 0 && errno == ENOENT);
        if (task == "rotate") {
            for (int i = 0; i < 512; ++i) {
                STRATA_EXPECT(volume.Stat("/entry" + std::to_string(i), info) == 0 && !info.size_);
            }
        }
        if (published) {
            STRATA_EXPECT(volume.Stat("/empty", info) == 0 && !info.size_);
        } else {
            STRATA_EXPECT(volume.Stat("/empty", info) < 0 && errno == ENOENT);
        }
    } else if (task == "stream") {
        STRATA_EXPECT(volume.ReadFile("/stream", data) == 0);
        const bool published = !data.empty();
        STRATA_EXPECT((cut || !published) && (status != kCommitted || published));
        if (published) {
            Bytes expected(65536, 'x');
            expected.resize(131072, 'y');
            STRATA_EXPECT(data == expected);
        }
        STRATA_EXPECT(volume.ReadFile("/data", data) == 0 && data == before);
    } else if (task == "multi") {
        /*
         * Reject both mixed generations and partial file contents after each
         * complete, torn or last-synchronized image is opened independently.
         */
        STRATA_EXPECT(volume.ReadFile("/data", data) == 0);
        const bool published = data == after;
        STRATA_EXPECT((published || data == before) && (cut || !published));
        STRATA_EXPECT(status != kCommitted || published);
        auto peer = scratch;
        if (published) {
            peer.resize(peer.size() + 16384, 'b');
        }
        STRATA_EXPECT(volume.ReadFile("/scratch", data) == 0 && data == peer);
    } else if (task == "write" || task == "shutdown") {
        STRATA_EXPECT(volume.ReadFile("/data", data) == 0);
        STRATA_EXPECT((data == before || data == after) && (cut || data == before));
        STRATA_EXPECT(status != kCommitted || data == after);
    } else {
        STRATA_EXPECT(volume.ReadFile("/scratch", data) == 0);
        const auto keep      = task == "shrink" ? 65537U : 0U;
        const bool published = data.size() == keep;
        STRATA_EXPECT(
            (published || data == scratch) &&
            std::equal(data.begin(), data.end(), scratch.begin()));
        STRATA_EXPECT(task == "gc" ? published : (cut || !published));
        STRATA_EXPECT(status != kCommitted || published);

        /*
         * A restarted collector must consume every remaining marker exactly once.
         * Re-extending then reading also detects links left beyond the new EOF.
         */
        const auto anchor = task == "gc" ? 4096 : 0;
        if (anchor) {
            if (wal && status == kCommitted) {
                Version queued;
                STRATA_EXPECT(volume.Stat("/queued", queued) == 0);
            }

            /*
             * Resume via the worker, without asking a full foreground vacuum
             * to mask missing markers. One extra pass must be idempotent.
             */
            bool more = true;
            for (int pass = 0; more && pass < 12; ++pass) {
                STRATA_EXPECT(
                    volume.TriggerMaintenance() == 0 && volume.WaitForMaintenance(&more) == 0);
                STRATA_EXPECT(volume.ReadFile("/anchor", data) == 0 && data == Bytes(anchor, 'L'));
            }
            STRATA_EXPECT(!more);
            STRATA_EXPECT(
                volume.TriggerMaintenance() == 0 && volume.WaitForMaintenance(&more) == 0 && !more);
            STRATA_EXPECT(volume.VerifyStorage() == 0);
        } else {
            STRATA_EXPECT(volume.Reclaim() == 0);
        }
        if (published) {
            Space space;
            STRATA_EXPECT(volume.Usage(space) == 0);
#ifndef STRATA_NO_DEDUPLICATION
            STRATA_EXPECT(space.payload_ == 4096 + keep + anchor);
#else
            STRATA_EXPECT(
                space.payload_ == static_cast<std::int64_t>(before.size() + keep + anchor));
#endif
            STRATA_EXPECT(volume.Truncate("/scratch", scratch.size()) == 0);
            STRATA_EXPECT(volume.ReadFile("/scratch", data) == 0 && data.size() == scratch.size());
            STRATA_EXPECT(std::equal(data.begin(), data.begin() + keep, scratch.begin()));
            STRATA_EXPECT(
                std::all_of(data.begin() + keep, data.end(), [](auto byte) { return !byte; }));
        }
        STRATA_EXPECT(volume.ReadFile("/data", data) == 0 && data == before);
    }
#ifndef STRATA_NO_HISTORY
    std::vector<Snapshot> snapshots;
    STRATA_EXPECT(volume.Snapshots(snapshots) == 0 && snapshots.size() == 1);
    Bytes saved(before.size());
    STRATA_EXPECT(
        volume.PreadVersion("/data", snapshots.front().version_, saved.data(), saved.size(), 0) ==
            196608 &&
        saved == before);
#endif
}

/**
 * @brief Repeat the same operation, terminating after each successive volume or journal change.
 * @param executable Path to the current test binary.
 * @param root Unique directory owned by this test.
 * @param task Scenario identifier shared with the child process.
 */
void Exercise(const char* executable, const std::filesystem::path& root, const std::string& task) {
#ifdef STRATA_NO_CACHE
    /*
     * The two-window path requires a cached image. A zero-cache build
     * publishes each full run independently, covered by the normal write case.
     */
    if (task == "stream") {
        return;
    }
#endif
    const bool wal    = root.filename() == "wal";
    const auto prefix = task + "-";
    auto       base   = root / (prefix + "base");
    const bool resize = task != "write" && task != "shutdown" && task != "group" &&
                        task != "checkpoint" && task != "repair" && task != "rotate" &&
                        task != "capture" && task != "rollback" && task != "fork" &&
                        task != "prune" && !DestructiveEdit(task);
    Bytes      before(196608, 'a'), after = before;
    if (DestructiveEdit(task)) {
        std::mt19937 random(473);
        std::generate(
            before.begin(), before.end(), [&] { return static_cast<unsigned char>(random()); });
    }
    std::fill_n(after.begin() + 65535, 8192, 'b');
    after[65536]  = 'z';
    after[131073] = 'c';
    Bytes scratch(262144);
    for (std::size_t i = 0; i < scratch.size(); ++i) {
        scratch[i] = static_cast<unsigned char>(1 + i / 4096);
    }
    if (task != "replay") {
        Volume  volume;
        Options options{.metadata_backend_ = MetadataBackend::SQLITE};
        options.compression_           = 0;
        options.gc_interval_ms_        = 0;
        options.writeback_interval_ms_ = 0;
        if (resize) {
            options.block_size_ = 16384;
            options.page_size_  = 4096;
        }
        if (wal || root.filename() == "log") {
            options.metadata_backend_ = MetadataBackend::LOG;
        }
        STRATA_EXPECT(volume.Attach(base, options) == 0);
        auto fd = volume.Open("/data", O_CREAT | O_RDWR);
        STRATA_EXPECT(fd >= 0 && volume.Write(fd, before.data(), before.size()) == 196608);
        STRATA_EXPECT(volume.Close(fd) == 0);
#ifndef STRATA_NO_HISTORY
        std::int64_t id = 0;
        STRATA_EXPECT(volume.CreateSnapshot(id, "protected") == 0);
        if (task == "capture" || task == "rollback" || task == "fork" || task == "prune") {
            fd = volume.Open("/data", O_RDWR);
            STRATA_EXPECT(fd >= 0 && volume.Pwrite(fd, after.data() + 65535, 8192, 65535) == 8192);
            STRATA_EXPECT(volume.Pwrite(fd, "c", 1, 131073) == 1 && volume.Close(fd) == 0);
            if (task != "capture") {
                std::int64_t next = 0;
                STRATA_EXPECT(volume.CreateSnapshot(next, "new") == 0);
                if (task == "fork") {
                    STRATA_EXPECT(volume.Rollback(id) == 0);
                }
            }
        }
#endif
        if (task == "rotate") {
            /*
             * Build multiple immutable leaves and force an initial checkpoint.
             * The writer will merge a later namespace transaction into them.
             */
            STRATA_EXPECT(volume.Batch([](Volume& batch) {
                for (int i = 0; i < 512; ++i) {
                    const int entry = batch.Open("/entry" + std::to_string(i), O_CREAT | O_WRONLY);
                    STRATA_EXPECT(entry >= 0 && batch.Close(entry) == 0);
                }
                return 0;
            }) == 0);
            STRATA_EXPECT(volume.Reclaim() == 0);
        }
        if (task == "stream") {
            fd = volume.Open("/stream", O_CREAT | O_RDWR);
            STRATA_EXPECT(fd >= 0 && volume.Close(fd) == 0 && volume.Flush() == 0);
        }
        if (resize) {
            fd = volume.Open("/scratch", O_CREAT | O_RDWR);
            STRATA_EXPECT(fd >= 0 && volume.Write(fd, scratch.data(), scratch.size()) == 262144);
            STRATA_EXPECT(volume.Close(fd) == 0);
            if (task == "gc") {
                /*
                 * Leave a reusable hole before a live tail payload. The worker
                 * must move that payload and retire the old position atomically.
                 */
                for (auto name : {"/hole", "/anchor"}) {
                    Bytes bytes(4096, name[1] == 'h' ? 'H' : 'L');
                    fd = volume.Open(name, O_CREAT | O_RDWR);
                    STRATA_EXPECT(fd >= 0 && volume.Write(fd, bytes.data(), bytes.size()) == 4096);
                    STRATA_EXPECT(volume.Close(fd) == 0);
                }
                STRATA_EXPECT(volume.Unlink("/hole") == 0);
                STRATA_EXPECT(volume.Truncate("/scratch", 0) == 0 && volume.Flush() == 0);
            }
        }
    }
    if (task == "repair") {
        /*
         * Remove one copy in each slot. Interrupt repair itself, then require
         * another open to preserve the accepted generation and its snapshot.
         */
        std::fstream image(base, std::ios::binary | std::ios::in | std::ios::out);
        for (auto offset : {8, 4096 + 8}) {
            image.seekg(offset);
            int byte = image.get();
            STRATA_EXPECT(byte >= 0);
            image.seekp(offset);
            image.put(static_cast<char>(byte ^ 1));
        }
        image.close();
        STRATA_EXPECT(image.good());
    }
    for (int cut = 0; cut < 256; ++cut) {
        auto file    = root / (prefix + std::to_string(cut));
        auto durable = file;
        durable += "-synced";
        auto partial = file;
        partial += "-partial";
        STRATA_EXPECT(std::filesystem::copy_file(base, partial));
        STRATA_EXPECT(std::filesystem::copy_file(base, file));
        STRATA_EXPECT(std::filesystem::copy_file(base, durable));
        if (!wal && task == "replay") {
            for (auto copy : {file, durable, partial}) {
                copy += "-journal";
                STRATA_EXPECT(std::filesystem::copy_file(root / "replay-base-journal", copy));
            }
        }
        int status = Run(executable, file, cut);
        STRATA_EXPECT(status == kStopped || status == kCommitted);
        if (wal && task == "write" && !cut) {
            /*
             * The child has completed all three appends and skipped its Flush.
             * Capture them before Verify opens and seals this generation.
             */
            STRATA_EXPECT(std::filesystem::copy_file(file, root / "replay-base"));
        }
        if (!wal && task == "write" && root.filename() != "log" && status == kStopped) {
            /*
             * Keep the last interrupted writer with an active journal for a
             * separate sweep over interruptions inside recovery itself.
             */
            auto journal = file;
            journal += "-journal";
            if (std::ifstream(journal, std::ios::binary).get() > 0) {
                constexpr auto kReplace = std::filesystem::copy_options::overwrite_existing;
                STRATA_EXPECT(std::filesystem::copy_file(file, root / "replay-base", kReplace));
                STRATA_EXPECT(
                    std::filesystem::copy_file(journal, root / "replay-base-journal", kReplace));
            }
        }
        Verify(file, task, cut, status, before, after, scratch);
        Verify(durable, task, cut, status, before, after, scratch);
        const int fractured = Run(executable, partial, cut);
        STRATA_EXPECT(fractured == kStopped || fractured == kCommitted);
        Verify(partial, task, cut, fractured, before, after, scratch);
        if (status == kCommitted) {
            STRATA_EXPECT(cut > 3);
            std::printf(
                "Recovered %d interrupted %s boundaries in three crash models.\n",
                cut,
                task.c_str());
            return;
        }
    }
    STRATA_EXPECT(false);
}

}

/**
 * @brief Run each cut against an independent copy, preserving its journal for recovery.
 * @param argc Number of arguments.
 * @param argv Optional child path and selected native I/O operation on Windows.
 * @return Zero once all interrupted transactions have been checked.
 */
int main(int argc, char** argv) {
    if (argc == 3) {
        Writer(argv[1], std::atoi(argv[2]));
    }
    STRATA_EXPECT(argc == 1);
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    auto root = std::filesystem::temp_directory_path() /
                ("strata-recovery-" + std::to_string(std::random_device{}()));
    STRATA_EXPECT(std::filesystem::create_directory(root));
#ifndef STRATA_NO_SQLITE
    for (auto task :
         {"write", "replay", "group", "stream", "multi", "shrink", "zero", "gc", "shutdown"}) {
        Exercise(argv[0], root, task);
    }
#endif
#ifndef STRATA_NO_METADATA
    const auto wal = root / "wal";
    STRATA_EXPECT(std::filesystem::create_directory(wal));
    std::puts("Checking LOG WAL recovery");
    for (auto task : {"write", "replay", "shutdown", "checkpoint", "gc"}) {
        Exercise(argv[0], wal, task);
    }
#ifndef STRATA_NO_HISTORY
    for (auto task :
         {"unlink", "clear", "truncate", "tail", "capture", "rollback", "fork", "prune"}) {
        Exercise(argv[0], wal, task);
    }
#endif
    const auto log = root / "log";
    STRATA_EXPECT(std::filesystem::create_directory(log));
    std::puts("Checking log metadata recovery");
    for (auto task :
         {"write",
          "group",
          "stream",
          "multi",
          "shrink",
          "zero",
          "gc",
          "shutdown",
          "checkpoint",
          "repair",
          "rotate"}) {
        Exercise(argv[0], log, task);
    }
#endif
#ifndef STRATA_NO_HISTORY
    for (auto task :
         {"capture", "rollback", "fork", "prune", "unlink", "clear", "truncate", "tail"}) {
#ifndef STRATA_NO_SQLITE
        Exercise(argv[0], root, task);
#endif
#ifndef STRATA_NO_METADATA
        Exercise(argv[0], log, task);
#endif
    }
#endif
    STRATA_EXPECT(std::filesystem::remove_all(root) > 0);
    return 0;
}
