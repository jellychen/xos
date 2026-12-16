/**
 * @file doctor.cc
 * @brief Offline inspection, cancellation, redundant root repair and byte-exact file rescue.
 */

#include <components/strata/fs/dev.doctor.h>
#include <components/strata/fs/dev-cxx.h>
#include <components/strata/fs/container.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <random>
#include <semaphore>
#include <thread>

#ifdef STRATA_TEST_FORK
#include "receipt-io.h"

#include <csignal>
#include <poll.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace {

using namespace XOS::Strata;
using namespace XOS::Strata::Dev;
using Path  = std::filesystem::path;
using Bytes = std::vector<unsigned char>;

/**
 * @brief Keep assertions active for release builds.
 * @param valid Required invariant.
 * @param line Source location.
 */
void Check(bool valid, int line) {
    if (!valid) {
        std::fprintf(stderr, "doctor:%d errno=%d\n", line, errno);
        std::abort();
    }
}

#define STRATA_CHECK(expr) Check((expr), __LINE__)
#define STRATA_OK(expr) STRATA_CHECK((expr) == Status::SUCCESS)

/**
 * @brief Load an independent host image for byte comparisons.
 * @param path Existing private fixture.
 * @return All bytes, including any unused suffix.
 */
Bytes Read(const Path& path) {
    Bytes         data(std::filesystem::file_size(path));
    std::ifstream input(path, std::ios::binary);
    STRATA_CHECK(input.read(reinterpret_cast<char*>(data.data()), data.size()).good());
    return data;
}

/**
 * @brief Change one byte of a closed scratch file without using Strata.
 * @param path Existing private fixture.
 * @param offset Physical host position.
 */
void Damage(const Path& path, std::size_t offset) {
    std::fstream io(path, std::ios::binary | std::ios::in | std::ios::out);
    char         value = 0;
    STRATA_CHECK(io.seekg(offset).get(value).good());
    STRATA_CHECK(io.seekp(offset).put(value ^ 0x40).good());
}

/**
 * @brief Receive worker-only events. Semaphores allow deterministic external cancellation.
 */
struct Observer {
    /**
     * @brief Worker owner, initiating thread and ordered event counts.
     */
    Doctor&         job_;
    std::thread::id caller_ = std::this_thread::get_id();
    unsigned        starts_ = 0, progress_ = 0, ends_ = 0;
    Status          final_ = Status::NOT_OPEN;

    /**
     * @brief Optional callback stop or handshake with the owner during a content pass.
     */
    bool                  stop_ = false, pause_ = false;
    DoctorPhase           phase_ = DoctorPhase::CONTENT;
    std::binary_semaphore entered_{0}, resume_{0};

    /**
     * @brief Assert lifetime, ordering and reentrancy while observing each worker event.
     * @param report Borrowed event snapshot.
     * @param context Non-null observer for this job.
     * @return False at the configured cancellation point.
     */
    static bool Receive(const DoctorReport& report, void* context) {
        auto& self = *static_cast<Observer*>(context);
        STRATA_CHECK(self.caller_ != std::this_thread::get_id() && self.job_.IsRunning());
        STRATA_CHECK(self.job_.Wait() == Status::BUSY && !self.ends_);
        if (report.event_ == DoctorEvent::STARTED) {
            STRATA_CHECK(!self.starts_ && !self.progress_);
            ++self.starts_;
        } else if (report.event_ == DoctorEvent::FINISHED) {
            STRATA_CHECK(self.starts_ == 1);
            ++self.ends_;
            self.final_ = report.status_;
        } else {
            STRATA_CHECK(self.starts_ == 1);
            ++self.progress_;
            STRATA_CHECK(report.completed_bytes_ <= report.total_bytes_);
        }
        if (report.event_ == DoctorEvent::PROGRESS && report.phase_ == self.phase_ &&
            (report.completed_bytes_ > 0 || !report.total_bytes_)) {
            if (self.pause_) {
                self.entered_.release();
                self.resume_.acquire();
            }
            return !self.stop_;
        }
        return true;
    }
};

/**
 * @brief Collect and validate the terminal result.
 * @param job Accepted request.
 * @param expected Exact status.
 * @return Complete copy of the report.
 */
DoctorReport Finish(Doctor& job, Status expected = Status::SUCCESS) {
    DoctorReport report;
    const auto   status = job.Wait(&report);
    if (status != expected) {
        std::fprintf(
            stderr,
            "status=%d expected=%d errno=%d phase=%d workspace=%s rows=%llu payload=%lld\n",
            int(status),
            int(expected),
            report.error_,
            int(report.phase_),
            report.workspace_.c_str(),
            (unsigned long long)report.records_,
            (long long)report.payload_);
    }
    STRATA_CHECK(status == expected && report.status_ == expected);
    STRATA_CHECK(!job.IsRunning() && report.event_ == DoctorEvent::FINISHED);
    STRATA_CHECK(job.Wait() == expected);
    return report;
}

/**
 * @brief Use many page boundaries, immutable tables and manual GC in each fixture.
 * @return Deterministic LOG settings.
 */
Options Settings() {
    Options options;
    options.metadata_backend_          = MetadataBackend::LOG;
    options.page_size_                 = 4096;
    options.block_size_                = 1 << 20;
    options.metadata_checkpoint_bytes_ = 1;
    options.gc_interval_ms_            = 0;
    options.compression_               = 0;
    options.span_deduplication_        = false;
    return options;
}

/**
 * @brief Commit a structurally valid tree containing one deliberately incorrect relationship.
 * @param file Private copy of a closed fixture.
 * @param table Relationship to corrupt under the real transactional pager.
 * @param variant Parent corruption to inject, ignored for all other tables.
 */
void BreakIndex(const Path& file, XOS::Strata::Detail::Table table, unsigned variant = 0) {
    using namespace XOS::Strata::Detail;
    Database   db;
    int        fresh = 0;
    const auto path  = file.u8string();
    STRATA_CHECK(
        db.Open(
            reinterpret_cast<const char*>(path.c_str()), RegisterContainer(), Settings(), fresh) &&
        !fresh);
    Row config, row;
    STRATA_CHECK(db.Read(Data(Table::CONFIG), config));
    Backing(db).content_end_ = config.Value().size() == 24 ? config.Int(2) : config.Int(10);
    if (table == Table::PARENTS) {
        /*
         * This fixture has two retained commits. Keep all record checksums
         * valid so the relationship checks alone must detect each fault.
         */
        const auto child = config.Int(15);
        const Data key(table, child);
        STRATA_CHECK(db.Need(key, row, 16) && row.Int() > 0 && row.Int() + 1 < child);
        switch (variant) {
        case 0:  db.Erase(key); break;
        case 1:  db.Put(key, Data(child, 0)); break;
        case 2:  db.Put(key, Data(row.Int(), row.Int())); break;
        case 3:  db.Put(key, Data(child - 1, 0)); break;
        case 4:  db.Put(Data(table, child + 1), Data(child, 0)); break;
        case 5:  db.Put(key, Data(row.Int())); break;
        default: STRATA_CHECK(false);
        }
    } else if (table == Table::WORKSPACE_FREE) {
        const Data prefix(Table::WORKSPACE_BLOCK);
        STRATA_CHECK(db.Read(prefix, row, 1, prefix));
        db.Put(Data(table, row.Int()));
    } else if (table == Table::PAYLOAD) {
        const Data prefix(table);
        STRATA_CHECK(db.Read(prefix, row, 1, prefix));
        db.Put(row.Key(), Data(row.Int() + 1, row.Int(1), row.Int(2), row.Int(3), row.Int(4)));
    } else {
        STRATA_CHECK(table == Table::CHILD);
        db.Erase(Data(table, "/", "live"));
    }
    STRATA_CHECK(!db.error_ && db.End(true) == SQLITE_OK);
}

/**
 * @brief Exercise compression, sparse data, page deltas, retention and the selected live view.
 * @param root Private scratch directory.
 */
void Retained(const Path& root) {
    const auto                file = root / "retained";
    std::vector<Bytes>        model;
    std::vector<std::int64_t> versions;
    Bytes                     current(150037, 'a');
    std::mt19937              random(1737);
    {
        Workspace work;
        Options   options;
        options.gc_interval_ms_ = 0;
        options.retention_      = 64;
        STRATA_OK(work.Open(file, options));
        STRATA_OK(work.WriteFile("/data", current));
        const auto fd = work.Native().Open("/data", O_RDWR);
        STRATA_CHECK(fd >= 0);
        for (unsigned i = 0; i < 48; ++i) {
            if (i % 9 == 3) {
                const auto size = 25000 + random() % 250000;
                STRATA_CHECK(work.Native().Ftruncate(fd, size) == 0);
                current.resize(size);
            }
            const auto offset = random() % 280000;
            Bytes      patch(11 + i, static_cast<unsigned char>(i + 1));
            STRATA_CHECK(
                work.Native().Pwrite(fd, patch.data(), patch.size(), offset) ==
                static_cast<std::int64_t>(patch.size()));
            current.resize(std::max(current.size(), offset + patch.size()));
            std::copy(patch.begin(), patch.end(), current.begin() + offset);
            std::int64_t version = 0;
            STRATA_OK(work.CreateVersion(version));
            versions.push_back(version);
            model.push_back(current);
        }
        STRATA_CHECK(work.Native().Close(fd) == 0);
        STRATA_OK(work.SetRetention(9));
        STRATA_OK(work.TriggerGc());
        STRATA_OK(work.WaitForGc());
        STRATA_OK(work.Rollback(versions[42]));
        STRATA_OK(work.Shutdown());
    }

    Doctor     job;
    const auto before = Read(file);
    STRATA_OK(job.Start(file));
    STRATA_CHECK(Finish(job).snapshots_ == 9);
    for (std::size_t i = 39; i < versions.size(); ++i) {
        const auto copy = root / ("snapshot-" + std::to_string(i));
        STRATA_OK(job.RecoverFile(file, "/data", versions[i], copy));
        Finish(job);
        STRATA_CHECK(Read(copy) == model[i]);
    }
    STRATA_OK(job.RecoverFile(file, "/data", 0, root / "checkout"));
    Finish(job);
    STRATA_CHECK(Read(root / "checkout") == model[42]);
    STRATA_OK(job.RecoverFile(file, "/data", versions[38], root / "expired"));
    Finish(job, Status::NOT_FOUND);
    STRATA_CHECK(!std::filesystem::exists(root / "expired") && Read(file) == before);
}

/**
 * @brief Check cancellation from a worker callback and another thread, then resubmit.
 * @param file Closed volume with more than one MiB of ordinary content.
 * @param job Idle reader.
 */
void Cancel(const Path& file, Doctor& job) {
    const auto image = Read(file);
    for (const auto phase :
         {DoctorPhase::OPEN, DoctorPhase::METADATA, DoctorPhase::CONTENT, DoctorPhase::GARBAGE}) {
        Observer observer{job};
        observer.phase_ = phase;
        observer.stop_  = true;
        STRATA_OK(job.Start(file, Observer::Receive, &observer));
        const auto report = Finish(job, Status::CANCELLED);
        STRATA_CHECK(observer.starts_ == 1 && observer.progress_ && observer.ends_ == 1);
        STRATA_CHECK(observer.final_ == Status::CANCELLED && report.phase_ == phase);
    }
    Observer observer{job};
    observer.pause_ = true;
    STRATA_OK(job.Start(file, Observer::Receive, &observer));
    observer.entered_.acquire();
    STRATA_CHECK(job.Start(file) == Status::BUSY);
    Doctor other;
    STRATA_OK(other.Start(file));
    Finish(other, Status::BUSY);
    job.Cancel();
    observer.resume_.release();
    Finish(job, Status::CANCELLED);
    STRATA_CHECK(observer.ends_ == 1 && image == Read(file));
}

/**
 * @brief Exercise mutable heads, retained versions, binary corruption and historical rescue.
 * @param root Empty scratch directory.
 * @param bytes Independent original file.
 */
void Single(const Path& root, const Bytes& bytes) {
    const auto file = root / "single";
    Doctor     job;
    STRATA_CHECK(job.Wait() == Status::NOT_OPEN);
    STRATA_OK(job.Start(file));
    Finish(job, Status::NOT_FOUND);
    STRATA_CHECK(!std::filesystem::exists(file));
    const auto empty = root / "empty";
    std::ofstream(empty, std::ios::binary).close();
    STRATA_OK(job.Start(empty, nullptr, nullptr, DoctorMode::RECOVER));
    Finish(job, Status::IO_ERROR);
    STRATA_CHECK(std::filesystem::file_size(empty) == 0);
#ifndef STRATA_NO_SQLITE
    const auto other = root / "sqlite";
    {
        Options options;
        options.metadata_backend_ = MetadataBackend::SQLITE;
        Workspace sqlite;
        STRATA_OK(sqlite.Open(other, options));
        STRATA_OK(sqlite.WriteFile("/file", "sqlite"));
        STRATA_OK(sqlite.Shutdown());
    }
    const auto sqliteBytes = Read(other);
    STRATA_OK(job.Start(other, nullptr, nullptr, DoctorMode::RECOVER));
    Finish(job, Status::UNSUPPORTED);
    STRATA_CHECK(Read(other) == sqliteBytes);
#endif

    std::int64_t first = 0, next = 0;
    Bytes        later = bytes;
    later[1] ^= 7;
    later[4001] ^= 9;
    {
        Workspace work;
        STRATA_OK(work.Open(file, Settings()));
        STRATA_OK(work.CreateDirectory("/docs"));
        STRATA_OK(work.WriteFile("/docs/file", bytes));
        STRATA_OK(work.CreateVersion(first, "original", "rescue target"));
        STRATA_OK(work.ForkBranch("experiment"));
        STRATA_OK(work.CheckoutBranch("experiment"));
        STRATA_OK(work.WriteFile("/docs/file", later));
        STRATA_OK(work.Rename("/docs/file", "/docs/latest"));
        STRATA_OK(work.CreateVersion(next, "changed"));
        STRATA_OK(work.RemoveFile("/docs/latest"));
        STRATA_OK(work.WriteFile("/live", "tail"));
        STRATA_OK(work.WriteFile("/scratch", bytes));
        STRATA_OK(work.Flush());
        STRATA_OK(work.Truncate("/scratch", 0));
        STRATA_OK(work.Flush());
        STRATA_OK(work.Shutdown());
    }
    const auto image = Read(file);
    Observer   observer{job};
    STRATA_OK(job.Start(file, Observer::Receive, &observer));
    const auto report = Finish(job);
    STRATA_CHECK(report.workspaces_ == 1 && report.snapshots_ == 2 && report.pages_ > 0);
    STRATA_CHECK(
        report.payloads_ && report.verified_bytes_ >= bytes.size() && report.discards_ > 0);
    STRATA_CHECK(observer.starts_ == 1 && observer.progress_ >= 4 && observer.ends_ == 1);
    STRATA_CHECK(image == Read(file));
    Cancel(file, job);
    using XOS::Strata::Detail::Table;
    for (auto table : {Table::CHILD, Table::PAYLOAD}) {
        const auto copy = root / (table == Table::CHILD ? "dangling" : "overcount");
        STRATA_CHECK(std::filesystem::copy_file(file, copy));
        BreakIndex(copy, table);
        const auto invalid = Read(copy);
        STRATA_OK(job.Start(copy, nullptr, nullptr, DoctorMode::RECOVER));
        const auto failure = Finish(job, Status::IO_ERROR);
        STRATA_CHECK(
            failure.phase_ ==
            (table == Table::CHILD ? DoctorPhase::METADATA : DoctorPhase::GARBAGE));
        STRATA_CHECK(Read(copy) == invalid);
    }
    for (unsigned fault = 0; fault < 6; ++fault) {
        const auto copy = root / ("invalid-parent-" + std::to_string(fault));
        STRATA_CHECK(std::filesystem::copy_file(file, copy));
        BreakIndex(copy, Table::PARENTS, fault);
        const auto invalid = Read(copy);
        for (const auto mode : {DoctorMode::CHECK, DoctorMode::RECOVER}) {
            STRATA_OK(job.Start(copy, nullptr, nullptr, mode));
            const auto failure = Finish(job, Status::IO_ERROR);
            STRATA_CHECK(failure.phase_ == DoctorPhase::METADATA && !failure.repaired_roots_);
            STRATA_CHECK(Read(copy) == invalid);
        }
    }
    STRATA_OK(job.RecoverFile(file, "/live", 0, root / "head"));
    Finish(job);
    STRATA_CHECK(Read(root / "head") == Bytes({'t', 'a', 'i', 'l'}) && Read(file) == image);

    Damage(file, 128);
    const auto broken = Read(file);
    STRATA_OK(job.Start(file));
    STRATA_CHECK(Finish(job, Status::NEEDS_REPAIR).damaged_roots_ == 1 && Read(file) == broken);
    Observer cancelRepair{job};
    cancelRepair.stop_  = true;
    cancelRepair.phase_ = DoctorPhase::REPAIR;
    STRATA_OK(job.Start(file, Observer::Receive, &cancelRepair, DoctorMode::RECOVER));
    STRATA_CHECK(!Finish(job, Status::CANCELLED).repaired_roots_ && Read(file) == broken);
    STRATA_OK(job.Start(file, nullptr, nullptr, DoctorMode::RECOVER));
    STRATA_CHECK(Finish(job).repaired_roots_ == 1);
    STRATA_OK(job.Start(file));
    STRATA_CHECK(!Finish(job).damaged_roots_);

    /*
     * An armed branch WAL rotates a root even when its unpublished tail is
     * empty. The committed tree pages and file bytes must remain identical.
     */
    const auto repaired = Read(file);
    STRATA_CHECK(
        image.size() == repaired.size() &&
        std::equal(image.begin() + 8192, image.end(), repaired.begin() + 8192));

    const auto output = root / "export";
    Observer   stop{job};
    stop.stop_  = true;
    stop.phase_ = DoctorPhase::EXPORT;
    STRATA_OK(job.RecoverFile(file, "/docs/file", first, output, Observer::Receive, &stop));
    Finish(job, Status::CANCELLED);
    STRATA_CHECK(!std::filesystem::exists(output));

    /*
     * Corrupt only a later page. The first snapshot must remain extractable
     * without accepting the damaged head as healthy or rewriting the source.
     */
    const auto found = std::search(image.begin(), image.end(), later.begin(), later.begin() + 128);
    STRATA_CHECK(found != image.end());
    Damage(file, static_cast<std::size_t>(found - image.begin()) + 1);
    const auto damaged = Read(file);
    STRATA_OK(job.Start(file));
    const auto failed = Finish(job, Status::IO_ERROR);
    STRATA_CHECK(failed.phase_ == DoctorPhase::CONTENT && failed.payload_ > 0);
    STRATA_OK(job.RecoverFile(file, "/docs/latest", next, output));
    Finish(job, Status::IO_ERROR);
    STRATA_CHECK(!std::filesystem::exists(output));
    STRATA_OK(job.RecoverFile(file, "/docs/file", first, output));
    Finish(job);
    STRATA_CHECK(Read(output) == bytes && Read(file) == damaged);
    STRATA_OK(job.RecoverFile(file, "/docs/file", first, output));
    Finish(job, Status::ALREADY_EXISTS);
    STRATA_CHECK(Read(output) == bytes);
    STRATA_OK(job.RecoverFile(file, "/missing", first, root / "missing"));
    Finish(job, Status::NOT_FOUND);

    Damage(file, 128);
    const auto mixed = Read(file);
    STRATA_OK(job.Start(file, nullptr, nullptr, DoctorMode::RECOVER));
    STRATA_CHECK(!Finish(job, Status::IO_ERROR).repaired_roots_ && Read(file) == mixed);
    Damage(file, 4096 - 512 + 128);
    const auto invalid = Read(file);
    STRATA_OK(job.Start(file, nullptr, nullptr, DoctorMode::RECOVER));
    Finish(job, Status::IO_ERROR);
    STRATA_CHECK(invalid == Read(file));
}

/**
 * @brief Cross-check outer garbage and independent histories without opening live sessions.
 * @param root Scratch directory.
 * @param bytes Expected retained content.
 */
void Directory(const Path& root, const Bytes& bytes) {
    const auto   file    = root / "directory";
    const auto   output  = root / "child";
    std::int64_t version = 0;
    {
        WorkspaceVolume volume;
        STRATA_OK(volume.Open(file, 0, 0, 0));
        for (const auto* name : {"gone", "one", "two"}) {
            Workspace child;
            STRATA_OK(volume.CreateWorkspace(name, child, Settings()));
            STRATA_OK(child.WriteFile("/same", bytes));
            STRATA_OK(child.CreateVersion(version, name));
            STRATA_OK(child.RemoveFile("/same"));
            STRATA_OK(child.Shutdown());
        }
        STRATA_OK(volume.DeleteWorkspace("gone"));
        STRATA_OK(volume.Shutdown());
    }
    const auto original = Read(file);
    Doctor     job;
    STRATA_OK(job.StartVolume(file));
    const auto report = Finish(job);
    STRATA_CHECK(report.workspaces_ == 2 && report.free_blocks_ > 0 && report.snapshots_ == 2);
    STRATA_OK(job.RecoverFile(file, "/same", version, output, nullptr, nullptr, "two"));
    Finish(job);
    STRATA_CHECK(Read(output) == bytes && Read(file) == original);
    Damage(file, 128);
    STRATA_OK(job.StartVolume(file, nullptr, nullptr, DoctorMode::RECOVER));
    STRATA_CHECK(Finish(job).repaired_roots_ == 1);
    STRATA_OK(job.StartVolume(file));
    STRATA_CHECK(Finish(job).workspaces_ == 2);
    BreakIndex(file, XOS::Strata::Detail::Table::WORKSPACE_FREE);
    const auto broken = Read(file);
    STRATA_OK(job.StartVolume(file, nullptr, nullptr, DoctorMode::RECOVER));
    STRATA_CHECK(
        Finish(job, Status::IO_ERROR).phase_ == DoctorPhase::GARBAGE && Read(file) == broken);
}

#ifdef STRATA_TEST_FORK
/**
 * @brief Stop a repair at the selected physical I/O boundary on a disposable copy.
 * @param file Closed volume with one unsealed and fully written WAL mutation.
 * @param event Before or after write or sync, or a torn half write.
 * @param ordinal One-based occurrence within the repair.
 */
void InterruptRepair(const Path& file, int event, int ordinal) {
    const auto path = file.parent_path() / "cut";
    STRATA_CHECK(std::filesystem::copy_file(file, path));
    Damage(path, 128);

    /*
     * Only the child opens the damaged copy. Wait for the instrumented host
     * to confirm the exact I/O point before killing that specific process.
     */
    int pipe[2];
    STRATA_CHECK(::pipe(pipe) == 0);
    std::fflush(stdout);
    const auto pid = ::fork();
    STRATA_CHECK(pid >= 0);
    if (!pid) {
        ::close(pipe[0]);
        STRATA_CHECK(::dup2(pipe[1], STDOUT_FILENO) == STDOUT_FILENO);
        ::close(pipe[1]);
        const auto point = std::to_string(event) + "," + std::to_string(ordinal);
        STRATA_CHECK(::setenv("STRATA_RECEIPT_POINT", point.c_str(), 1) == 0);
        ReceiptInstall(StrataVfs());
        ReceiptArm();
        Doctor job;
        STRATA_OK(job.Start(path, nullptr, nullptr, DoctorMode::RECOVER));
        Finish(job);
        std::_Exit(5);
    }
    ::close(pipe[1]);
    struct pollfd channel{pipe[0], POLLIN, 0};
    char          reply[96]{};
    const auto    count =
        ::poll(&channel, 1, 15000) > 0 ? ::read(pipe[0], reply, sizeof(reply) - 1) : -1;
    ::close(pipe[0]);
    int       status = 0;
    const int killed = ::kill(pid, SIGKILL);
    STRATA_CHECK(::waitpid(pid, &status, 0) == pid);
    STRATA_CHECK(!killed && count > 0 && WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL);
    STRATA_CHECK(
        std::string(reply) ==
        "cut " + std::to_string(event) + " " + std::to_string(ordinal) + " main\n");

    Doctor retry;
    STRATA_OK(retry.Start(path, nullptr, nullptr, DoctorMode::RECOVER));
    Finish(retry);
    STRATA_OK(retry.Start(path));
    STRATA_CHECK(Finish(retry).wal_transactions_ == 0);
    Workspace work;
    Bytes     actual;
    STRATA_OK(work.Open(path));
    STRATA_OK(work.ReadFile("/live", actual));
    STRATA_CHECK(actual == Bytes({'a', 'X', 'Y', 'Z'}));
    STRATA_OK(work.Shutdown());
    STRATA_CHECK(std::filesystem::remove(path));
}

/**
 * @brief Kill a writer after a WAL mutation, inspect without sealing, then recover and reopen.
 * @param file Fresh LOG filename.
 */
void Interrupted(const Path& file) {
    const auto child = fork();
    STRATA_CHECK(child >= 0);
    if (!child) {
        Options options;
        options.log_wal_               = true;
        options.writeback_interval_ms_ = 0;
        options.gc_interval_ms_        = 0;
        Volume writer;
        STRATA_CHECK(writer.Attach(file, options) == 0);
        const auto fd = writer.Open("/live", O_RDWR | O_CREAT);
        STRATA_CHECK(fd >= 0 && writer.Write(fd, "abc", 3) == 3 && writer.Flush() == 0);
        STRATA_CHECK(writer.Pwrite(fd, "XYZ", 3, 1) == 3);
        Space usage;
        STRATA_CHECK(writer.Usage(usage) == 0 && usage.wal_transactions_ > 0);
        ::kill(::getpid(), SIGKILL);
        std::_Exit(99);
    }
    int status = 0;
    STRATA_CHECK(
        waitpid(child, &status, 0) == child && WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL);

    /*
     * One replica repair and one WAL rotation each perform a write with
     * two barriers. Interrupt both sides of every call and both half writes.
     */
    for (const int event : {2, 3, 4, 5, 8}) {
        const int count = event == 4 || event == 5 ? 4 : 2;
        for (int ordinal = 1; ordinal <= count; ++ordinal) {
            InterruptRepair(file, event, ordinal);
        }
    }
    const auto before = Read(file);
    Doctor     job;
    STRATA_OK(job.Start(file));
    STRATA_CHECK(Finish(job).wal_transactions_ > 0 && Read(file) == before);
    STRATA_OK(job.Start(file, nullptr, nullptr, DoctorMode::RECOVER));
    STRATA_CHECK(Finish(job).wal_transactions_ > 0);
    STRATA_OK(job.Start(file));
    STRATA_CHECK(Finish(job).wal_transactions_ == 0);
    Workspace reader;
    STRATA_OK(reader.Open(file));
    Bytes actual;
    STRATA_OK(reader.ReadFile("/live", actual));
    STRATA_CHECK(actual == Bytes({'a', 'X', 'Y', 'Z'}));
    STRATA_OK(reader.Shutdown());
}
#endif

}

/**
 * @brief Run destructive fault injection only against private random fixtures.
 * @return Zero when every event and reference byte matches.
 */
int main() {
    const auto root = std::filesystem::temp_directory_path() /
                      ("strata-doctor-" + std::to_string(std::random_device{}()));
    STRATA_CHECK(std::filesystem::create_directory(root));
#ifdef STRATA_TEST_FORK
    Interrupted(root / "wal");
#endif
    Bytes        bytes((3 << 20) + 321);
    std::mt19937 random(7263);
    std::generate(bytes.begin(), bytes.end(), [&] { return static_cast<unsigned char>(random()); });
    Single(root, bytes);
    Directory(root, bytes);
    Retained(root);
    for (const auto& entry : std::filesystem::directory_iterator(root)) {
        STRATA_CHECK(entry.path().extension() != ".part");
    }
    std::filesystem::remove_all(root);
    std::puts("doctor: verification, cancellation, recovery and byte comparisons passed");
    return 0;
}
