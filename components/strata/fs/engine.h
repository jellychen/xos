/**
 * @file engine.h
 * @brief Transaction and descriptor state for an exclusively opened volume.
 */

#ifndef STRATA_FS_ENGINE_H
#define STRATA_FS_ENGINE_H

#include "cached-frame.h"
#include "edit-record.h"
#include "fit-cursor.h"
#include "frame-pool.h"
#include "dirty-page.h"
#include "read-cache.h"
#include "payload-slices.h"
#include "node-cache.h"
#include "pack-cursor.h"
#include "database/database.h"
#include "volume.h"
#include "profile.h"
#include "page-codec.h"
#include "handle-table.h"
#include "open-index.h"
#include "span-index.h"
#include "version-index.h"
#include "write-buffer.h"

#include <array>
#include <atomic>
#include <map>
#include <mutex>
#include <set>
#include <unordered_map>
#include <utility>

namespace XOS::Strata::Detail {

/**
 * @brief POSIX directory type bits.
 */
constexpr int kDirectory = 0040000;

/**
 * @brief POSIX regular file type bits.
 */
constexpr int kRegular = 0100000;

/**
 * @brief Largest valid offset and sentinel for the current revision.
 */
constexpr Number kMax = INT64_MAX;

/**
 * @brief Serializes one volume connection. Internal errors carry POSIX errno values.
 */
class Engine {
public:

    /**
     * @brief Serialize one call and translate internal errors to errno.
     * @param action Synchronous callback executed under the volume lock.
     * @param attached Whether a successfully opened volume is required.
     * @param defer Keep pending writes for Pwrite or a capacity adjustment after ENOSPC.
     * @param preserve Read the selected snapshot or change the selector without rebuilding indexes.
     * @param names Allow independent name operations to extend the prevalidated command queue.
     * @return Callback result or -1 with errno set.
     */
    template <typename Action>
    Number Run(
        const Action& action,
        bool          attached = true,
        bool          defer    = false,
        bool          preserve = false,
        bool          names    = false) {
        /*
         * Batch callbacks can reenter this lock on the same thread.
         */
        std::lock_guard lock(mutex_);
        const auto      state = exit_.load(std::memory_order_relaxed);
        if (state == ExitState::CLOSING || state == ExitState::CLOSED) {
            errno = state == ExitState::CLOSING ? EBUSY : EBADF;
            return -1;
        }
        if ((attached && !db_.IsOpen()) || (!attached && failed_.load(std::memory_order_acquire))) {
            errno = failed_.load(std::memory_order_acquire) && db_.error_ ? db_.error_ : EBADF;
            return -1;
        }
        if (editing_) {
            errno = EBUSY;
            return db_.Fail(EBUSY);
        }
        if (!batch_) {
            db_.error_ = 0;
        }
        if (!names && !buffered_.names_.empty()) {
            ApplyNames();
        }
        if (!defer && buffered_.pending_ && !db_.error_) {
            Drain();
        }
        if (!preserve && attached && selected_.load(std::memory_order_relaxed) && !db_.error_) {
            Project();
        }
#ifndef STRATA_NO_PERF
        auto before = preserve ? db_.Operations() : 0;
#endif
        Number result = db_.error_ ? -1 : action();
        if (!group_ && grant_ > cache_budget_) {
            ReduceCache(cache_budget_);
        }
#ifndef STRATA_NO_PERF
        if (preserve && current_profile) {
            current_profile->view_operations_ += db_.Operations() - before;
        }
#endif
        if (db_.error_) {
            errno = db_.error_;
            return -1;
        }
        return result;
    }

    /**
     * @brief Read immutable data or switch the live view without rebuilding secondary indexes.
     * @param action Synchronous callback under the volume lock.
     * @param defer Allow reads of committed history while a mutable file is still buffered.
     * @return Callback result or minus one with errno.
     */
    template <typename Action>
    Number ViewCall(const Action& action, bool defer = false) {
        return Run(action, true, defer, true);
    }

    /**
     * @brief Return the selected immutable boundary or the materialized head sentinel.
     * @return Upper revision bound under the volume lock.
     */
    Number Boundary() const noexcept {
        return selected_.load(std::memory_order_relaxed) ? baseline_ : kMax;
    }

    /**
     * @brief Prepare writable indexes and descriptor bindings on first mutation after checkout.
     */
    void Project();

    /**
     * @brief Account for net changes after a write has installed its final block links.
     */
    void CompareChanges();

    /**
     * @brief Recompute the change count on upgrade, redaction or removal of the baseline.
     */
    void Recount();

    /**
     * @brief Begin a private write transaction unless the caller owns a batch.
     * @param spill Nonzero LOG recovery budget for a group drained under byte pressure.
     * @return True while mutations may proceed.
     */
    bool Begin(Number spill = 0);

    /**
     * @brief Append a positioned write or use the normal transaction for an ineligible request.
     * @param fd Private writable description.
     * @param buffer Borrowed input bytes.
     * @param count Input length in bytes.
     * @param offset Nonnegative logical byte offset.
     * @return Accepted length or minus one with a sticky error.
     */
    Number Stage(int fd, const void* buffer, std::size_t count, Number offset);

    /**
     * @brief Combine decreasing EOF changes until the first observation or write barrier.
     * @param fd Validated descriptor, or zero for a path operation.
     * @param path Existing file path.
     * @param size Requested logical length in bytes.
     * @param immediate Require synchronous truncation for this descriptor.
     */
    void StageResize(int fd, const std::string& path, Number size, bool immediate);

    /**
     * @brief Serve a read from the latest buffered state without forcing a commit.
     * @param fd Volume descriptor with read access.
     * @param buffer Caller-owned output.
     * @param count Requested bytes.
     * @param offset Starting byte for a positioned read.
     * @param positioned Whether to leave the cursor intact.
     * @return Transferred bytes or minus one with a sticky error.
     */
    Number ReadCurrent(int fd, void* buffer, std::size_t count, Number offset, bool positioned);

    /**
     * @brief Copy a range from the pending image, decoding a complete frame when necessary.
     * @param file Locked writer with a nonempty image.
     * @param output Destination for the requested interval.
     * @param count Number of bytes, already clipped to EOF.
     * @param offset Starting position within the logical image.
     * @return Zero on success or minus one after recording the error.
     */
    int ReadImage(const WriteRun& file, unsigned char* output, std::size_t count, Number offset);

    /**
     * @brief Replay sparse fragments over the base image of a visible range.
     * @param run Per-file edits protected by the volume lock.
     * @param output Base bytes with any extended suffix already zeroed.
     * @param count Logical byte count after EOF clipping.
     * @param offset Starting file offset.
     */
    void Overlay(WriteRun& run, unsigned char* output, std::size_t count, Number offset);

    /**
     * @brief Submit a full cached prefix while retaining its bytes until the joint commit.
     * @param file The only active append run, with a page-aligned prefix.
     * @return True with a private transaction open, false after a failed submission.
     */
    bool PreparePrefix(WriteRun& file);

    /**
     * @brief Continue an aligned append or overwrite a previously committed split image.
     * @param fd Private writer descriptor.
     * @param buffer Bytes borrowed for this call.
     * @param count Validated positive input length.
     * @param offset Starting position in the file.
     * @return True for an accepted write. Check the database error before falling back.
     */
    bool StageWindow(int fd, const void* buffer, std::size_t count, Number offset);

    /**
     * @brief Commit a group, keeping every source buffer intact until publication succeeds.
     * @param only Optional writer to drain on close.
     * @param target Preferred ordered prefix length, zero for a full barrier.
     * @param pressure Allow bounded LOG deferral on byte, image or writer-slot pressure.
     */
    void Drain(WriteRun* only = nullptr, std::size_t target = 0, bool pressure = false);

    /**
     * @brief Commit pending writes at their first-write deadline under the volume lock.
     */
    void WriteBack();

    /**
     * @brief Perform at most one overdue background operation.
     * @param lock Held engine lock, which can be yielded around collection.
     * @return Next monotonic deadline, or the maximum time point when idle.
     */
    std::chrono::steady_clock::time_point Service(std::unique_lock<std::recursive_mutex>& lock);

    /**
     * @brief Reserve hash checkpoints within the existing grant on sustained multi-file growth.
     * @param growth Number of new logical bytes in this write.
     * @return Remaining capacity for dense images.
     */
    Number ImageRoom(Number growth) noexcept;

    /**
     * @brief Use the physical volume's cache grants for a shared workspace.
     * @param need Desired logical byte allowance, zero to inspect the current grant.
     * @return Effective decoded content budget.
     */
    Number CacheLimit(Number need = 0) noexcept {
        return !group_ || need <= grant_ ? grant_ : group_->Claim(*this, need);
    }

    /**
     * @brief Select a standalone cache budget at recovery or successful publication.
     * @param size Committed host length, independent of sparse file sizes.
     */
    void ResizeCache(Number size) noexcept {
        cache_budget_ = Options::CacheBudget(size, options_.cache_bytes_);
        if (grant_ < cache_budget_) {
            grant_ = cache_budget_;
        }
    }

    /**
     * @brief Release clean content at a safe operation boundary under the engine lock.
     * @param target Maximum allowance to retain.
     * @return Number of bytes relinquished, zero if a writer still owns the grant.
     */
    Number ReduceCache(Number target) noexcept;

    /**
     * @brief Scheduling and cache lifetime are independent of the child VFS close.
     */
    std::mutex        ownership_;
    unsigned          owners_ = 1;
    WorkspaceCatalog* parent_ = nullptr;

    /**
     * @brief Non-owning host stream visible to the directory only while registered.
     */
    struct WorkspaceFile* stream_ = nullptr;
    WorkGroup*            group_  = nullptr;
    Number                grant_  = 0;

    /**
     * @brief New standalone target. An active writer may still own a larger grant.
     */
    Number                                cache_budget_ = 0;
    std::chrono::steady_clock::time_point next_gc_{};

    /**
     * @brief Start the shared background worker once with the volume mutex held.
     * @return Zero on success, or minus one with a sticky database error.
     */
    int StartWorker();

    /**
     * @brief Post a generation after worker startup without taking the engine lock.
     * @return Zero or minus one with errno.
     */
    int PostMaintenance();

    /**
     * @brief Advance a bounded maintenance stage and inspect remaining durable work.
     * @return True when a follow-up slice should be scheduled.
     */
    bool Collect();

    /**
     * @brief Rebuild metadata in a separate durable transaction, then trim the host.
     * @param pages Reclamation budget in 8 KiB units, zero for all.
     * @return Zero on success, or minus one with errno on failure.
     */
    int Vacuum(Number pages);

    /**
     * @brief Wake and join the writer before releasing any borrowed state.
     */
    void StopWriter();

    /**
     * @brief Flush accepted work and close the private pager under the volume lock.
     * @return True if the worker should exit, false if a failed close needs attention.
     */
    bool FinishShutdown();

    /**
     * @brief Accept an independent ordinary empty-file operation for later materialization.
     * @param from Source path, empty for creation.
     * @param to Target path, empty for deletion.
     * @param mode Creation mode, zero otherwise.
     * @return True if accepted or failed. False selects the existing eager path.
     */
    bool StageName(const std::string& from, const std::string& to, int mode);

    /**
     * @brief Materialize queued commands into the open pager transaction before observation.
     */
    void ApplyNames();

    /**
     * @brief Open or extend a workspace metadata transaction under the volume lock.
     * @return True if the caller can submit a namespace mutation.
     */
    bool BeginMetadata();

    /**
     * @brief End an isolated metadata mutation, restoring the preceding group on failure.
     * @param files Previous live file count.
     * @param bytes Previous logical size.
     * @param differences Previous visible difference count.
     */
    void EndMetadata(Number files, Number bytes, Number differences);

    /**
     * @brief Finish an outstanding namespace group before a durability boundary.
     */
    void FlushMetadata();

    /**
     * @brief Share a transaction for pure namespace changes with no payload allocations.
     * @param action Prevalidated namespace mutation under the volume lock.
     * @param immediate Bypass grouping for synchronous descriptions or complex tree changes.
     */
    template <typename Action>
    void NamespaceChange(const Action& action, bool immediate = false) {
        if (immediate || batch_ || options_.log_wal_ || options_.metadata_batch_size_ <= 1) {
            Change(action, !immediate);
            return;
        }
        if (db_.error_ || !BeginMetadata()) {
            return;
        }
        const auto files       = files_;
        const auto bytes       = bytes_;
        const auto differences = differences_;
        Mutate(action);
        EndMetadata(files, bytes, differences);
    }

    /**
     * @brief Publish exactly one revision. The first error prevents any commit.
     * @param action Synchronous operation under the recursive engine lock.
     * @param allowWal Ordinary requests may return after a recoverable WAL append.
     */
    template <typename Action>
    void Change(const Action& action, bool allowWal = false) {
        if (db_.error_ || (!batch_ && !Begin())) {
            return;
        }
        Mutate(action);
        if (!batch_) {
            Finish(allowWal);
        }
    }

    /**
     * @brief Assign a revision and enforce quotas inside the active transaction.
     * @param action Mutation of the exclusively owned tree.
     */
    template <typename Action>
    void Mutate(const Action& action) {
        if (seq_ >= kMax - 1) {
            db_.Fail(EOVERFLOW);
        } else {
            ++seq_;
            action();
            if (!comparisons_.empty()) {
                CompareChanges();
            }
            if (files_ > options_.max_files_ || bytes_ > options_.max_volume_size_) {
                db_.Fail(ENOSPC);
            }
        }
    }

    /**
     * @brief Finalize the generation or roll back the entire transaction on error.
     * @param allowWal Permit deferred synchronization on an opted-in LOG workspace.
     * @param spill The transaction was opened with a pressure spill budget.
     */
    void Finish(bool allowWal = false, bool spill = false);

    /**
     * @brief Stabilize outstanding WAL records before reuse or a durability acknowledgement.
     * @param force Request a full host barrier even if there is no outstanding group.
     */
    void SealWal(bool force = false);

    /**
     * @brief Publish buffered data and guarantee a full sync in this request.
     */
    void Synchronize();

    /**
     * @brief Fail closed after an uncertain commit. Only a fresh instance may recover.
     */
    void Disconnect() noexcept;

    /**
     * @brief Forget speculative cache entries and restore the committed allocation boundary.
     */
    void Abort() noexcept;

    /**
     * @brief Validate volume geometry, recover pending work and acquire exclusive ownership.
     * @param file Host path to the single volume container.
     * @param options Creation settings used only for an empty file.
     * @param stream Locked logical workspace or null for an ordinary host file.
     */
    void
    Init(const std::filesystem::path& file, const Options& options, sqlite3_file* stream = nullptr);

    /**
     * @brief Prune old workspace snapshots in one metadata transaction.
     * @param limit Maximum retained snapshots in addition to the live state.
     */
    void Retain(Number limit);

    /**
     * @brief Exclusive content end in the open transaction.
     */
    Number tail_ = 0;

    /**
     * @brief Content high-water mark of the last committed transaction.
     */
    Number committed_tail_ = 0;

#ifndef STRATA_NO_CACHE
    /**
     * @brief Bounded live path cache. Historical and detached objects bypass this map.
     */
    NodeCache heads_;

    /**
     * @brief Compressed images for large open sets, charged against the ordinary cache grant.
     */
    FramePool frames_;

    /**
     * @brief Recently decoded pages sharing the remaining file cache budget.
     */
    ReadCache read_cache_;

    /**
     * @brief Verified raw spans shared across active files, charged to cached_.
     */
    PayloadSlices payload_slices_;
#endif

    /**
     * @brief Owned, unencrypted live file images indexed by absolute path.
     */
    std::unordered_map<std::string, Bytes> cache_;

    /**
     * @brief Verified, independent small-file frames and their matching live heads.
     * @details Keep both under the existing grant, invalidated together before publication.
     */
    std::unordered_map<std::string, CachedFrame> encoded_;

    /**
     * @brief Return all unpinned file images before revoking the grant or undoing a transaction.
     * @param remaining Keep hash checkpoints only during normal image eviction with room to spare.
     */
    void ClearImages([[maybe_unused]] Number remaining = 0) noexcept {
        cache_.clear();
        encoded_.clear();
#ifndef STRATA_NO_CACHE
        frames_.Clear();
        if (remaining > 0 && payload_slices_.Charge() <= remaining) {
            cached_ = payload_slices_.Charge();
            return;
        }
        payload_slices_.Clear();
#endif
        cached_ = 0;
    }

    /**
     * @brief Sum of decoded images, compressed entries and shared hash checkpoints.
     */
    Number cached_ = 0;

    /**
     * @brief Secret storage isolated from the volume, or empty when unavailable.
     */
    KeyStore* keys_ = nullptr;

    /**
     * @brief Absolute backing path used for free space queries.
     */
    std::filesystem::path file_;

    /**
     * @brief Forbid new GC requests and reattachment after an indeterminate commit.
     */
    std::atomic<bool> failed_{false};

    /**
     * @brief Exclusive connection for all metadata in the volume.
     */
    Database db_;

    /**
     * @brief Effective persisted settings filtered by build capabilities.
     */
    Options options_;

    /**
     * @brief Persist a format guard once the first named branch has been published.
     */
    bool branched_ = false, committed_branched_ = false;

    /**
     * @brief Format guard for immutable publication nodes and dual branch selectors.
     */
    bool layers_ = false, committed_layers_ = false;

#ifndef STRATA_NO_CACHE
    /**
     * @brief Exact descendant and ancestor pairs proven under the workspace lock.
     * Branch history is immutable. Visibility must still be checked on every lookup.
     */
    std::array<std::pair<Number, Number>, 64> ancestry_{};
#endif

    /**
     * @brief Last allocated revision. Aborted changes may leave gaps.
     */
    Number seq_ = 0;

    /**
     * @brief Latest workspace snapshot, retained count and last legacy path revision.
     */
    Number snapshot_ = 0, snapshot_count_ = 0, legacy_ = 0;

    /**
     * @brief Selected baseline, number of visibly different paths and deferred index state.
     * @details Lock-free stat hits must bypass the materialized cache during a checkout.
     */
    Number            baseline_ = 0, differences_ = 0;
    std::atomic<bool> selected_{false};

    /**
     * @brief Last committed selection for failed transactions and the oldest descriptor boundary.
     */
    Number committed_baseline_ = 0, committed_differences_ = 0, oldest_view_ = kMax;
    bool   committed_selected_ = false;

    /**
     * @brief Only paths touched during one mutation need checking against the saved baseline.
     */
    std::vector<std::string> comparisons_;
    bool                     projecting_ = false;

    /**
     * @brief Read-only version list invalidated on a committed catalog change.
     */
    VersionIndex catalog_;

    /**
     * @brief Open descriptions indexed by private descriptor number.
     */
    HandleTable handles_;

#ifndef STRATA_NO_CACHE
    /**
     * @brief Descriptor aliases under the same volume lock as the handle table.
     */
    OpenIndex open_index_;

    /**
     * @brief Return the generation valid for descriptor hints only.
     * @return An odd value during a mutation, otherwise the last valid generation.
     */
    [[nodiscard]] std::uint64_t PageEpoch() const noexcept {
        return open_index_.Generation(epoch_.load(std::memory_order_relaxed));
    }
#endif

    /**
     * @brief All private descriptors below this candidate are in use, starting at three.
     */
    int next_descriptor_ = 3;

    /**
     * @brief An exclusive external user holds the volume open across independent calls.
     */
    bool leased_ = false;

    /**
     * @brief Release publication makes the completed shutdown and status visible to pollers.
     */
    std::atomic<ExitState> exit_{ExitState::RUNNING};
    int                    exit_error_ = 0;

    /**
     * @brief Seal the request generation against concurrent maintenance posts at shutdown.
     */
    static constexpr std::uint64_t closing_bit_ = std::uint64_t{1} << 63;

    /**
     * @brief True while a callback owns the current transaction.
     */
    bool batch_ = false;

    /**
     * @brief Block same-thread descriptor and transaction changes during a scoped edit.
     */
    bool editing_ = false;

    /**
     * @brief Deferred writes are protected by the same lock as ordinary transactions.
     */
    WriteBuffer buffered_;

    /**
     * @brief Collection request generations and the last completed result under the volume lock.
     */
    std::atomic<std::uint64_t> requested_gc_{0}, admitted_gc_{0}, completed_gc_{0};
    int                        gc_error_   = 0;
    bool                       collecting_ = false;

    /**
     * @brief Bounded search hints shared by periodic and explicitly requested collection.
     */
    PackCursor pack_;

    /**
     * @brief Contiguous encoded payload run and its starting address in the content stream.
     */
    Bytes  run_;
    Number run_start_ = 0;

    /**
     * @brief Uncompressed adjacent pages pinned by one WriteRun through its content flush.
     * @details Only one of borrowed_ and run_ can be nonempty under the volume lock.
     */
    ByteView borrowed_;

    /**
     * @brief Inspect bytes staged for a contiguous physical write, including deduplication reads.
     * @return A view valid until the next allocation or flush under the same volume lock.
     */
    [[nodiscard]] ByteView Output() const noexcept {
        return borrowed_.empty() ? ByteView(run_) : borrowed_;
    }

    /**
     * @brief Unused suffix of a reclaimed extent, reserved until this run is flushed.
     */
    Number run_free_ = 0;

    /**
     * @brief Unconsumed part of one hole that predates the oldest pending WAL frame.
     * @details The writer withdraws this interval only for the duration of a spill.
     * Every commit restores the remaining suffix to both free-space indexes.
     */
    Number spill_start_ = 0, spill_end_ = 0;
    bool   spilling_ = false;

    /**
     * @brief Smallest request with no fitting extent in the current contiguous output run.
     */
    Number run_miss_ = kMax;

    /**
     * @brief Best-fit lower bounds shared by allocations in one transaction only.
     */
    std::array<FitCursor, 64> fits_{};

    /**
     * @brief Enable combining on a direct multi-page transfer outside a batch.
     */
    bool streaming_ = false;

    /**
     * @brief Odd during publication. Concurrent stat hits must observe one even epoch twice.
     */
    std::atomic<std::uint64_t> epoch_{0};

    /**
     * @brief Monotonic block identifier and live file and logical byte totals.
     */
    Number next_ = 0, files_ = 0, bytes_ = 0;

    /**
     * @brief Last committed counters restored on rollback.
     */
    Number committed_next_ = 0, committed_files_ = 0, committed_bytes_ = 0;

    /**
     * @brief Snapshot cursor and count restored after failed creation or pruning.
     */
    Number committed_snapshot_ = 0, committed_snapshot_count_ = 0;

    /**
     * @brief Retired extents remain unavailable to the allocator until commit.
     */
    std::vector<std::pair<Number, Number>> retired_;

    /**
     * @brief Reusable compression and page workspace under the transaction lock.
     */
    PageCodec codec_;
    SpanIndex spans_;
    Bytes     compressed_, page_;

    /**
     * @brief Protects all storage operations including reentrant batch calls.
     */
    std::recursive_mutex mutex_;
};

}

#endif
