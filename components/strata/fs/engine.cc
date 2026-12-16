/**
 * @file engine.cc
 * @brief Volume recovery, quotas and transactional metadata publication.
 */

#include "engine.h"

#include "arena.h"
#include "branches.h"
#include "container.h"
#include "history.h"
#include "links.h"
#include "index.h"
#include "profile.h"

namespace XOS::Strata::Detail {

namespace {

/**
 * @brief Validate stored limits before using them for offsets or allocations.
 * @param options Proposed geometry and limits.
 * @return True for an admissible volume.
 */
bool Valid(const Options& options) {
    return options.page_size_ >= 512 && options.page_size_ <= 16777216 &&
           options.block_size_ >= options.page_size_ && options.block_size_ <= 1073741824 &&
           options.block_size_ % options.page_size_ == 0 && options.retention_ > 0 &&
           options.compression_ >= 0 && options.compression_ <= 9 && options.cache_bytes_ >= 0 &&
           options.reclaim_pages_ >= 0 && options.max_file_size_ > 0 &&
           options.max_file_size_ <= kCapacity && options.max_volume_size_ > 0 &&
           options.max_volume_size_ <= kCapacity && options.max_files_ > 0;
}

}

/**
 * @brief Shrink a grant only between operations, once dirty images have been published.
 * @param target Maximum new grant in bytes.
 * @return Bytes released to the caller's budget.
 */
Number Engine::ReduceCache(Number target) noexcept {
    if (grant_ <= target || buffered_.pending_ || editing_ || batch_) {
        return 0;
    }

    buffered_.Evict();
#ifndef STRATA_NO_CACHE
    if (cached_ > target) {
        ClearImages();
    }
    read_cache_.Trim((target - cached_) / options_.page_size_);
#endif
    const auto released = grant_ - target;
    grant_              = target;
    return released;
}

/**
 * @brief Recover the private pager and restore the committed volume geometry.
 * @param file Host volume path.
 * @param options Session settings and initial geometry for a fresh store.
 * @param stream Locked logical workspace or null for an ordinary host file.
 */
void Engine::Init(const std::filesystem::path& file, const Options& options, sqlite3_file* stream) {
    if (db_.IsOpen()) {
        db_.Fail(EBUSY);
        return;
    }
    std::error_code error;
    pack_            = {};
    file_            = std::filesystem::absolute(file, error);
    auto        utf8 = file_.u8string();
    std::string name(reinterpret_cast<const char*>(utf8.data()), utf8.size());
    const char* vfs = RegisterContainer();
    if (error || !vfs || file.empty() || file == ":memory:" || name.find('\0') != name.npos) {
        db_.Fail(EINVAL);
        return;
    }

    /*
     * Transient working memory limits never affect the persisted geometry.
     */
    constexpr Number kMaxBuffer = 1LL << 30;
    if (options.log_wal_ &&
        (options.metadata_backend_ != MetadataBackend::LOG || !options.workspace_ ||
         !options.writeback_bytes_ || options.unsafe_no_sync_)) {
        db_.Fail(EINVAL);
        return;
    }
    if (options.mapped_read_bytes_ < 0 || options.mapped_read_bytes_ > (2LL << 20) ||
        options.metadata_checkpoint_bytes_ < 0 ||
        options.metadata_checkpoint_bytes_ > (4LL << 20) || options.edit_bytes_ < 0 ||
        options.edit_bytes_ > kMaxBuffer || options.flush_bytes_ < 0 ||
        options.flush_bytes_ > kMaxBuffer || options.writeback_bytes_ < 0 ||
        options.spill_wal_bytes_ < 0 || options.spill_wal_bytes_ > kMaxBuffer ||
        options.writeback_bytes_ > kMaxBuffer || (options.unsafe_no_sync_ && !options.workspace_) ||
        options.writeback_files_ < 1 || options.writeback_files_ > 65536 ||
        options.writeback_slice_files_ < 0 || options.writeback_slice_files_ > 65536 ||
        options.writeback_interval_ms_ < 0 || options.writeback_interval_ms_ > INT32_MAX ||
        options.metadata_batch_size_ < 0 || options.metadata_batch_size_ > 65536 ||
        options.reclaim_segments_ < 0 || options.reclaim_segments_ > 65536 ||
        options.gc_interval_ms_ < 0 || options.gc_interval_ms_ > INT32_MAX) {
        db_.Fail(EINVAL);
        return;
    }

    /*
     * Native open starts an exclusive transaction. All failures close this partially opened tree.
     */
#ifndef STRATA_UNSAFE_BENCH
    if (options.unsafe_no_sync_) {
        db_.Fail(ENOTSUP);
        return;
    }
#endif
    int fresh = 0;
    if (!db_.Open(name.c_str(), vfs, options, fresh, stream, group_ ? &group_->pages_ : nullptr)) {
        catalog_.Invalidate();
        db_.Close();
        return;
    }
    Backing(db_).window_.limit_ = stream ? 0 : options.mapped_read_bytes_;
    Row  row;
    bool dirty   = false;
    bool upgrade = false;
    baseline_ = differences_ = 0;
    selected_.store(false, std::memory_order_relaxed);
    oldest_view_ = kMax;
    branched_ = committed_branched_ = false;
    layers_ = committed_layers_ = false;
#ifndef STRATA_NO_CACHE
    ancestry_ = {};
#endif
    if (fresh) {
        options_ = options;
#ifdef STRATA_NO_HISTORY
        options_.retention_ = 1;
#endif
#ifdef STRATA_NO_COMPRESSION
        options_.compression_ = 0;
#endif
        seq_  = 1;
        tail_ = next_ = files_ = bytes_ = 0;
        snapshot_ = snapshot_count_ = legacy_ = 0;
    } else if (
        db_.Read(Data(Table::CONFIG), row) &&
        (row.Value().size() == 17 * 8 || row.Value().size() == 18 * 8 ||
         row.Value().size() == 21 * 8 ||
         (row.Value().size() == 22 * 8 && (row.Int(21) == 1 || row.Int(21) == 2)))) {
        branched_ = committed_branched_ = row.Value().size() == 22 * 8;
        layers_ = committed_layers_ = branched_ && row.Int(21) == 2;
        /*
         * Only the first nine fields are persistent. Keep the caller's session settings
         * independent of both the on-disk field order and the public Options layout.
         */
        options_                  = options;
        options_.block_size_      = row.Int();
        options_.page_size_       = row.Int(1);
        options_.retention_       = row.Int(2);
        options_.compression_     = static_cast<int>(row.Int(3));
        options_.cache_bytes_     = row.Int(4);
        options_.reclaim_pages_   = row.Int(5);
        options_.max_file_size_   = row.Int(6);
        options_.max_volume_size_ = row.Int(7);
        options_.max_files_       = row.Int(8);

        /*
         * Restore the revision counter, content tail, object sequence and quota usage.
         */
        seq_   = row.Int(9);
        tail_  = row.Int(10);
        next_  = row.Int(11);
        files_ = row.Int(12);
        bytes_ = row.Int(13);
        dirty  = row.Int(14) != 0;

        /*
         * Older volumes retained individual revisions. Preserve those as read-only
         * history. The longer record prevents older writers from pruning pinned rows.
         */
        const bool legacy   = row.Value().size() == 17 * 8;
        snapshot_           = legacy ? 0 : row.Int(15);
        snapshot_count_     = legacy ? 0 : row.Int(16);
        legacy_             = legacy ? seq_ : row.Int(17);
        upgrade             = row.Value().size() == 18 * 8;
        baseline_           = upgrade ? snapshot_ : row.Int(18);
        differences_        = row.Int(19);
        const auto selected = row.Int(20);
        selected_.store(selected != 0, std::memory_order_relaxed);
        if (baseline_ < 0 || baseline_ > snapshot_ || (!baseline_ != !snapshot_) ||
            differences_ < 0 || selected < 0 || selected > 1 ||
            (selected && (!baseline_ || differences_)) ||
            (baseline_ && baseline_ != snapshot_ &&
             !db_.Read(Data(Table::SNAPSHOT, baseline_), row))) {
            db_.Fail(EIO);
        }
        if (snapshot_ < 0 || snapshot_ > seq_ || snapshot_count_ < 0 ||
            snapshot_count_ > options_.retention_ || (snapshot_ == 0) != (snapshot_count_ == 0) ||
            legacy_ < 0 || legacy_ > seq_ || (snapshot_ && snapshot_ <= legacy_) ||
            (snapshot_ && !db_.Read(Data(Table::SNAPSHOT, snapshot_), row))) {
            db_.Fail(EIO);
        }
    } else {
        db_.Fail(EIO);
    }

    /*
     * A configured workspace budget must never weaken the default durable open.
     */
    if (!options_.workspace_) {
        options_.writeback_bytes_ = 0;
    }
    if (!options_.writeback_bytes_) {
        options_.writeback_interval_ms_ = 0;
        options_.metadata_batch_size_   = 0;
    }
#ifndef STRATA_NO_METADATA
    Backing(db_).content_end_ = tail_;
    options_.packed_log_      = Backing(db_).layout_.count_ != 0;
    options_.zstd_            = Backing(db_).layout_.zstd_;
#else
    options_.packed_log_ = false;
    options_.zstd_       = false;
#endif
    if (!Valid(options_) || seq_ <= 0 || seq_ >= kMax || tail_ < 0 || tail_ > kCapacity ||
        next_ < 0 || files_ < 0 || bytes_ < 0 || files_ > options_.max_files_ ||
        bytes_ > options_.max_volume_size_ ||
        (tail_ && Backing(db_).PhysicalSize() < Backing(db_).Position(false, tail_ - 1) + 1)) {
        db_.Fail(fresh ? EINVAL : EIO);
    }
#ifdef STRATA_NO_HISTORY
    if (options_.retention_ != 1 || snapshot_) {
        db_.Fail(ENOTSUP);
    }
#endif
#ifdef STRATA_NO_COMPRESSION
    if (options_.compression_) {
        db_.Fail(ENOTSUP);
    }
#endif
#ifdef STRATA_NO_CACHE
    options_.cache_bytes_ = 0;
#endif
    if (db_.error_) {
        catalog_.Invalidate();
        db_.Close();
        return;
    }

    /*
     * Do not spend a durable commit on an ordinary clean reopen.
     */
    committed_tail_           = tail_;
    committed_files_          = files_;
    committed_bytes_          = bytes_;
    committed_next_           = next_;
    committed_snapshot_       = snapshot_;
    committed_snapshot_count_ = snapshot_count_;
    committed_baseline_       = baseline_;
    committed_differences_    = differences_;
    committed_selected_       = selected_.load(std::memory_order_relaxed);
    if (!group_) {
        ResizeCache(Backing(db_).CommittedSize(committed_tail_));
    }
    if (fresh) {
        Publish(*this, "/", {0, 0, kDirectory | 0755});
    }
    if (branched_ && !db_.error_) {
        /*
         * A selected branch can only expose the same baseline recorded with its head.
         * Refuse a missing catalogue entry instead of silently reverting to main.
         */
        const auto active = ActiveBranch(*this);
        Branch     main, current;
        if (!ReadBranch(*this, "main", main) ||
            (!active.empty() &&
             (!ReadBranch(*this, active, current) || current.head_ != baseline_))) {
            db_.Fail(EIO);
        }
    }
    /*
     * An offline reader must not remove anonymous revisions, rebuild indexes,
     * project a checkout, schedule GC or upgrade old formats during inspection.
     */
    if (db_.inspection_) {
        return;
    }
    bool changed = fresh || RemoveDetached(*this);
    if (upgrade) {
        /*
         * Earlier writers calculated equality by scanning at capture time. Convert
         * their active prefix once before enabling constant-work version publication.
         */
        Row checkout;
        if (db_.Read(Data(Table::CHECKOUT), checkout)) {
            auto id = checkout.Int();
            if (id > 0 && id <= snapshot_ && db_.Read(Data(Table::SNAPSHOT, id), row)) {
                baseline_ = id;
            }
            db_.Erase(Data(Table::CHECKOUT));
        }
        Recount();
        changed = true;
    }
#ifdef STRATA_NO_SEARCH
    changed = changed || !dirty;
#else
    if (dirty) {
        RebuildTokens(*this);
        changed = true;
    }
#endif
    if (changed) {
        ++epoch_;
        Finish();
    } else if (!db_.error_ && db_.Check(db_.End(true))) {
        db_.Check(db_.Begin(false));
    }
    if (!db_.error_ && options_.gc_interval_ms_ && !buffered_.started_) {
        /*
         * A crash can leave only an unreferenced tail after the move committed
         * and before truncation. Recheck both streams in the worker before trimming.
         */
        auto&      container = Backing(db_);
        const bool excess    = container.logged_ && options_.reclaim_pages_ &&
                               container.PhysicalSize() > container.CommittedSize(committed_tail_);
        Row        hole;
        const Data prefix(Table::FREE);
        buffered_.resume_gc_ = excess || HasExpired(*this) || HasDiscarded(*this);
        if (!db_.error_ &&
            (buffered_.resume_gc_ || db_.FreePages() || db_.Read(prefix, hole, 1, prefix))) {
            StartWorker();
        }
    }
    if (db_.error_) {
        catalog_.Invalidate();
        db_.Close();
    }
}

/**
 * @brief Upgrade the read transaction and suspend concurrent cache hits.
 * @param spill Maximum pending LOG payload for a pressure spill, zero for a normal writer.
 * @return True when the writer cursor is ready.
 */
bool Engine::Begin(Number spill) {
    buffered_.Evict();
    FlushMetadata();
    if (db_.error_) {
        return false;
    }
    ++epoch_;
    fits_.fill({});
    if (!db_.Check(db_.Begin(true, spill))) {
        Abort();
        return false;
    }
    return true;
}

/**
 * @brief Expire workspace snapshots inside one transaction.
 * @param limit Number of workspace snapshots to keep.
 */
void Engine::Retain(Number limit) {
#ifdef STRATA_NO_HISTORY
    if (limit != 1) {
        db_.Fail(ENOTSUP);
        return;
    }
#endif
    if (batch_ || limit <= 0) {
        db_.Fail(batch_ ? EBUSY : EINVAL);
        return;
    }
    FlushMetadata();
    if (db_.error_) {
        return;
    }
    /*
     * The lock covers validation and the subsequent write. Reject impossible
     * limits before opening a writer, touching markers or invalidating caches.
     * A new snapshot still computes its own pins inside its write transaction.
     */
    const auto previous  = options_.retention_;
    const bool preflight = branched_ && limit < previous && snapshot_count_ > limit;
    const auto pins      = preflight ? BranchPins(*this, limit) : std::set<Number>{};
    if (db_.error_) {
        return;
    }
    options_.retention_ = limit;
    Change([&] {
        if (limit < previous) {
            PruneSnapshots(*this, limit, preflight ? &pins : nullptr);
            /*
             * Catalogue changes are atomic. Physical reclamation can span
             * many checkpoints and must not exhaust the transaction arena.
             */
            if (!db_.error_) {
                CollectExpired(*this, 256);
            }
        }
    });
    if (db_.error_) {
        options_.retention_ = previous;
    }
}

/**
 * @brief Complete a fresh durability boundary under the volume mutex.
 */
void Engine::Synchronize() {
    /*
     * A commit can already have issued the full barrier. Never reuse one
     * from a previous request, a failed commit or before a subsequent trim.
     * A pending WAL still needs its own publication regardless of this flag.
     */
    Backing(db_).synced_ = false;
    Drain();
    FlushMetadata();
    if (!db_.error_) {
        SealWal(!Backing(db_).synced_);
    }
}

/**
 * @brief Wait for a WAL group once and stop the connection on uncertain publication.
 * @param force Request a full host barrier even if the last group is already durable.
 */
void Engine::SealWal(bool force) {
    if (db_.error_) {
        return;
    }
    const bool pending = db_.PendingWal();
    if (pending) {
        db_.Check(db_.Seal());
        spill_start_ = spill_end_ = 0;
    } else if (force) {
        auto* file = db_.file_;
        db_.Check(file->pMethods->xSync(file, SQLITE_SYNC_FULL));
    }
    if (db_.error_ && (options_.log_wal_ || pending)) {
        ++epoch_;
        Disconnect();
        ++epoch_;
    }
}

/**
 * @brief Commit all references, revisions and allocation counters in one pager transaction.
 * @param allowWal Allow a WAL group to amortize synchronization across ordinary requests.
 * @param spill Publish a full writeback buffer using its bounded WAL policy.
 */
void Engine::Finish(bool allowWal, bool spill) {
    /*
     * Every referenced extent must be in the main file before the metadata backend publishes its
     * roots.
     */
    bool freed = !retired_.empty();
    FlushContent(*this);
    if (!db_.error_) {
        Recycle(*this);
    }
    if (db_.error_) {
        Abort();
        return;
    }

#ifdef STRATA_NO_SEARCH
    constexpr int kDirty = 1;
#else
    constexpr int kDirty = 0;
#endif
    Data settings(
        options_.block_size_,
        options_.page_size_,
        options_.retention_,
        options_.compression_,
        options_.cache_bytes_,
        options_.reclaim_pages_,
        options_.max_file_size_,
        options_.max_volume_size_,
        options_.max_files_,
        seq_,
        tail_,
        next_,
        files_,
        bytes_,
        kDirty,
        snapshot_,
        snapshot_count_,
        legacy_,
        baseline_,
        differences_,
        static_cast<Number>(selected_.load(std::memory_order_relaxed)),
        layers_ ? 2 : 1);
    db_.Put(Data(Table::CONFIG), View(settings).substr(0, branched_ ? 22 * 8 : 21 * 8));
    if (!db_.error_ && collecting_ && options_.reclaim_pages_ && db_.FreePages()) {
        db_.Check(db_.Vacuum(std::min<Number>(128, options_.reclaim_pages_)));
    }

    /*
     * Never shorten the last recoverable content prefix on a deferred commit.
     * The first record owns the deadline, so a busy stream cannot postpone it.
     */
    const bool journal  = ((options_.log_wal_ && allowWal) || spill) && tail_ >= committed_tail_;
    const bool schedule = journal && options_.writeback_interval_ms_ && !db_.PendingWal();
    if (schedule && !db_.error_) {
        StartWorker();
    }
    if (!db_.error_ && !buffered_.started_ && options_.gc_interval_ms_ &&
        (freed || db_.FreePages() ||
         ((snapshot_ != committed_snapshot_ || snapshot_count_ != committed_snapshot_count_) &&
          HasExpired(*this)))) {
        StartWorker();
    }
#ifndef STRATA_NO_PERF
    auto commitStart = Timestamp();
#endif
    if (db_.error_) {
        Abort();
        return;
    }
    db_.ArmBranches(
        branched_ && options_.workspace_ && options_.writeback_bytes_ &&
        options_.spill_wal_bytes_ && !options_.unsafe_no_sync_);
    const bool trim = group_ && tail_ < committed_tail_ && options_.reclaim_pages_ && !collecting_;
    if (trim) {
        Backing(db_).trim_on_commit_ = tail_;
    }
    const auto status = db_.End(true, journal, spill && !allowWal);
    if (trim) {
        Backing(db_).trim_on_commit_ = -1;
    }
    if (!db_.Check(status)) {
        /*
         * Space exhaustion during a log append leaves the published interval
         * untouched. Keep the pending user data available for a retry.
         */
        if (db_.error_ == ENOSPC && db_.CanUndoPublication()) {
            Abort();
            return;
        }

        /*
         * A final sync may fail after the commit point. Leave the physical tail
         * untouched until pager recovery has determined which references survived.
         */
        Disconnect();
        ++epoch_;
        return;
    }

    /*
     * The unused part of a reservation belongs only to its original spill
     * group. A timed publication or a different writer may reuse that space.
     */
    if (!spill || !db_.PendingWal()) {
        spill_start_ = spill_end_ = 0;
    }
    if (schedule && db_.PendingWal()) {
        buffered_.wal_deadline_ =
            spill ? buffered_.deadline_
                  : std::chrono::steady_clock::now() +
                        std::chrono::milliseconds(options_.writeback_interval_ms_);
        buffered_.Notify();
    }

    /*
     * Only the committed tail is safe to truncate.
     */
#ifndef STRATA_NO_PERF
    if (current_profile) {
        current_profile->commit_ += Timestamp() - commitStart;
        ++current_profile->commits_;
        if (db_.PrivateCheckpoint()) {
            ++current_profile->private_commits_;
        } else if (db_.PendingWal()) {
            ++current_profile->wal_appends_;
        }
    }
#endif
    if (snapshot_ != committed_snapshot_ || snapshot_count_ != committed_snapshot_count_) {
        catalog_.Invalidate();
    }
#ifndef STRATA_NO_METADATA
    Backing(db_).content_end_ = tail_;
#endif
    bool shrink               = tail_ < committed_tail_;
    committed_branched_       = branched_;
    committed_layers_         = layers_;
    committed_tail_           = tail_;
    committed_files_          = files_;
    committed_bytes_          = bytes_;
    committed_next_           = next_;
    committed_snapshot_       = snapshot_;
    committed_snapshot_count_ = snapshot_count_;
    committed_baseline_       = baseline_;
    committed_differences_    = differences_;
    committed_selected_       = selected_.load(std::memory_order_relaxed);
    if (!group_) {
        ResizeCache(Backing(db_).CommittedSize(committed_tail_));
    }
    if (shrink && options_.reclaim_pages_ && !collecting_) {
        Backing(db_).Trim(tail_);
    }
    if (!db_.Check(db_.Begin(false))) {
        Disconnect();
    }
    ++epoch_;
}

/**
 * @brief Stop accepting work until a fresh instance has run pager recovery.
 */
void Engine::Disconnect() noexcept {
    failed_.store(true, std::memory_order_release);
#ifndef STRATA_NO_CACHE
    heads_.Clear();
    read_cache_.Clear();
#endif
    catalog_.Invalidate();
    db_.Close();
}

/**
 * @brief Invalidate uncommitted data and restore allocation counters before resuming readers.
 */
void Engine::Abort() noexcept {
#ifndef STRATA_NO_CACHE
    ancestry_ = {};
    heads_.Clear();
    read_cache_.Clear();
#endif
    ClearImages();
    retired_.clear();
    run_.clear();
    borrowed_    = {};
    run_miss_    = kMax;
    run_free_    = 0;
    spilling_    = false;
    spill_start_ = spill_end_ = 0;
    branched_                 = committed_branched_;
    layers_                   = committed_layers_;
    tail_                     = committed_tail_;
    next_                     = committed_next_;
    files_                    = committed_files_;
    bytes_                    = committed_bytes_;
    snapshot_                 = committed_snapshot_;
    snapshot_count_           = committed_snapshot_count_;
    baseline_                 = committed_baseline_;
    differences_              = committed_differences_;
    selected_.store(committed_selected_, std::memory_order_release);
    comparisons_.clear();
    if (db_.Check(db_.End(false)) && db_.Check(db_.Begin(false))) {
#ifndef STRATA_NO_METADATA
        Backing(db_).content_end_ = tail_;
#endif
        Backing(db_).Trim(tail_);
    } else {
        Disconnect();
    }
    ++epoch_;
}

}
