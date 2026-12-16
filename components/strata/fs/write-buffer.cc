/**
 * @file write-buffer.cc
 * @brief Merge ordered file writes under the volume lock before materializing pages.
 */

#include "engine.h"

#include "arena.h"
#include "container.h"
#include "history.h"
#include "io.h"
#include "pages.h"
#include "page-hash.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <thread>
#include <tuple>
#include <fcntl.h>

namespace XOS::Strata::Detail {

/**
 * @brief Add the newest canonical path after its writer has acquired a slot.
 */
void WriteBuffer::IndexLast() {
    /*
     * Small groups use inline hints and a scan. Rehash only at powers of
     * two, retaining bucket storage across commits without retaining names.
     */
    const auto count = files_.size();
    if (count <= writers_.size()) {
        return;
    }
    auto first = count - 1;
    if (paths_.size() < count) {
        paths_.assign(std::bit_ceil(count), 0);
        first = 0;
    }
    for (auto i = first; i < count; ++i) {
        auto& head           = Bucket(files_[i].path_);
        files_[i].next_path_ = head;
        head                 = static_cast<std::uint32_t>(i + 1);
    }
}

/**
 * @brief Find the final sibling across interleaved directories without borrowing path storage.
 * @param files Atomic prefix, or just the writer selected by close.
 */
void WriteBuffer::MarkParents(std::span<WriteRun> files) {
    if (files.size() == 1) {
        files.front().touch_parent_ = true;
        return;
    }

    constexpr std::size_t kMaxParents = 8192;
    const bool            indexed     = files.size() >= 64;
    if (indexed) {
        parents_.assign(std::bit_ceil(std::min(kMaxParents, 2 * files.size())), 0);
    }

    /*
     * A collision can only cause an extra update. Every skipped parent has
     * an exact later match, and the last child always publishes the root.
     */
    const auto parent = [](View path) { return path.substr(0, path.rfind('/')); };
    auto       next   = files.size();
    for (auto i = files.size(); i-- > 0;) {
        auto& file = files[i];
        if (file.successor_ && i + file.successor_ < files.size()) {
            continue;
        }
        const auto key = parent(file.path_);
        if (key.empty()) {
            file.touch_parent_ = i + 1 == files.size();
        } else if (indexed) {
            auto& hint         = parents_[std::hash<View>{}(key) & (parents_.size() - 1)];
            file.touch_parent_ = !hint || parent(files[hint - 1].path_) != key;
            hint               = static_cast<std::uint32_t>(i + 1);
        } else {
            file.touch_parent_ = next == files.size() || parent(files[next].path_) != key;
        }
        next = i;
    }
}

/**
 * @brief Append another image without borrowing a reference across vector growth.
 * @param file Single-writer slot with no outstanding size change.
 * @return Fresh slot ready for the complete replacement.
 */
WriteRun& WriteBuffer::Advance(WriteRun& file) {
    const auto index    = static_cast<std::size_t>(&file - files_.data());
    auto&      next     = files_.emplace_back();
    auto&      previous = files_[index];
    next.path_          = previous.path_;
    next.Capture(previous.Head());
    next.base_hash_    = previous.base_hash_;
    next.baseline_tag_ = previous.baseline_tag_;
    next.ResetWriter(previous.fd_);
    previous.ResetWriter(-1);
    previous.successor_ = static_cast<std::uint32_t>(files_.size() - 1 - index);
    ++predecessors_;
    writers_[static_cast<unsigned>(next.fd_) % writers_.size()] = files_.size() - 1;
    IndexLast();
    return next;
}

/**
 * @brief Restore a unique writer per path before Close reorders the group.
 * @param only Selected live writer.
 * @return Rebound pointer after compaction.
 */
WriteRun* WriteBuffer::Coalesce(WriteRun* only) {
    std::size_t length = 0, selected = 0;
    for (auto& file : files_) {
        if (file.successor_) {
            bytes_ -= file.bytes_;
            images_ -= static_cast<Number>(file.image_.size());
            continue;
        }
        if (&file == only) {
            selected = length;
        }
        if (&files_[length] != &file) {
            files_[length] = std::move(file);
        }
        ++length;
    }
    predecessors_ = 0;
    files_.resize(length);

    /*
     * Close can fail. Even on retry, publish the whole original interval
     * together now that its intermediate images have been released.
     */
    files_.front().followers_ = static_cast<std::uint32_t>(length - 1);
    paths_.clear();
    IndexLast();
    return &files_[selected];
}

/**
 * @brief Unlink a committed writer and preserve the index of all remaining files.
 * @param file Slot to remove from a multi-file group after successful publication.
 */
void WriteBuffer::Remove(WriteRun& file) noexcept {
    auto& last = files_.back();
    if (files_.size() == writers_.size() + 1) {
        paths_.clear();
    } else if (!paths_.empty()) {
        /*
         * Resolve the second link only after unlinking the first. The
         * removed writer can precede the moved writer in the same bucket.
         */
        const auto link = [&](WriteRun& item) -> std::uint32_t& {
            auto* entry = &Bucket(item.path_);
            while (&files_[*entry - 1] != &item) {
                entry = &files_[*entry - 1].next_path_;
            }
            return *entry;
        };
        link(file) = file.next_path_;
        if (&file != &last) {
            link(last) = static_cast<std::uint32_t>(&file - files_.data() + 1);
        }
    }
    if (&file != &last) {
        file = std::move(last);
    }
    files_.pop_back();

    /*
     * Close can move a later writer ahead of older dependencies. Treat all
     * surviving slots as one interval until this reordered cohort is gone.
     */
    files_.front().followers_ = static_cast<std::uint32_t>(files_.size() - 1);
}

/**
 * @brief Keep every edit between a file's first and latest write in the same publication.
 * @param target Desired prefix size, zero for an explicit barrier.
 * @return A complete prefix within the pending vector.
 */
std::size_t WriteBuffer::Prefix(std::size_t target) const noexcept {
    const auto count = files_.size();
    if (!target || target >= count) {
        return count;
    }

    /*
     * Bound the cost of moving and reindexing the tail for tiny configured
     * slices. Scan any newly included slots too, closing chains such as
     * A B A C B. After a partial close the first slot covers the whole cohort.
     * Individual distances inside it can still refer to removed writers.
     */
    auto end = std::max(target, (count + 15) / 16);
    for (std::size_t i = 0; i < end && end < count; ++i) {
        end = std::max(end, i + 1 + files_[i].followers_);
    }
    return std::min(end, count);
}

/**
 * @brief Start the shared background worker once with the volume mutex held.
 * @return Zero on success, or minus one with a sticky database error.
 */
int Engine::StartWorker() {
    if (buffered_.started_.load(std::memory_order_relaxed)) {
        return 0;
    }
    if (group_) {
        buffered_.started_.store(true, std::memory_order_release);
        buffered_.Notify();
        return 0;
    }
    int error = buffered_.worker_.Start(
        [](void* context) { static_cast<Engine*>(context)->WriteBack(); }, this);
    if (error) {
        return db_.Fail(error);
    }
    buffered_.started_.store(true, std::memory_order_release);
    return 0;
}

/**
 * @brief Commit pending writes at their first-write deadline under the volume lock.
 */
void Engine::WriteBack() {
    using Clock          = std::chrono::steady_clock;
    auto&            run = buffered_;
    std::unique_lock lock(mutex_);
    while (exit_.load(std::memory_order_acquire) != ExitState::CLOSED &&
           (!run.stopping_ || requested_gc_.load(std::memory_order_acquire) !=
                                  completed_gc_.load(std::memory_order_relaxed))) {
        const auto deadline = Service(lock);
        if (exit_.load(std::memory_order_acquire) == ExitState::CLOSED) {
            break;
        }
        /*
         * A busy timer can have another due publication immediately. Release
         * the engine between turns even when no blocking sleep is necessary.
         */
        lock.unlock();
        if (deadline > Clock::now()) {
            run.signal_->Wait(deadline);
        } else {
            std::this_thread::yield();
        }
        lock.lock();
    }
}

/**
 * @brief Service one deadline or one coalesced collection request for a single workspace.
 * @param lock Held engine lock.
 * @return Next deadline, with the minimum time point requesting another turn.
 */
std::chrono::steady_clock::time_point Engine::Service(
    std::unique_lock<std::recursive_mutex>& lock) {
    using Clock = std::chrono::steady_clock;
    auto& run   = buffered_;
    if (!group_ && grant_ > cache_budget_) {
        ReduceCache(cache_budget_);
    }
    const auto interval = std::chrono::milliseconds(options_.gc_interval_ms_);
    const auto never    = Clock::time_point::max();
    auto&      next     = next_gc_;
    if (next == Clock::time_point{}) {
        next = run.resume_gc_ ? Clock::now() : interval.count() ? Clock::now() + interval : never;
        run.resume_gc_ = false;
    }
    /*
     * Acquire the most recently published request. Requests arriving while
     * collection runs remain pending for the next pass.
     */
    const auto requests = requested_gc_.load(std::memory_order_acquire);
    const auto target   = requests & ~closing_bit_;
    bool       manual   = target != completed_gc_.load(std::memory_order_relaxed);
    if ((requests & closing_bit_) && !manual) {
        if (FinishShutdown()) {
            return never;
        }
        return Clock::time_point::min();
    }
    const auto now      = Clock::now();
    bool       dirty    = run.pending_ && options_.writeback_interval_ms_ && !run.error_;
    bool       metadata = run.metadata_ && options_.writeback_interval_ms_ && db_.IsOpen();
    const bool wal      = options_.writeback_interval_ms_ && db_.PendingWal();

    /*
     * An overdue group can have many remaining slices. A repeated try_lock
     * from the shared worker can win every turn on an unfair mutex. Give
     * queued clients a scheduling window between these turns, outside the
     * engine lock. Do not reset the deadline of any outstanding write.
     */
    const auto nextTurn = [&] {
        return run.pending_ && !run.error_ ? Clock::now() + std::chrono::milliseconds(1)
                                           : Clock::time_point::min();
    };
    if (wal && now >= run.wal_deadline_) {
        db_.error_ = 0;
        SealWal();
        if (db_.error_) {
            run.error_ = db_.error_;
        }
        return nextTurn();
    }
    if (metadata && now >= run.metadata_deadline_) {
        db_.error_ = 0;
        FlushMetadata();
        if (db_.error_) {
            run.error_ = db_.error_;
        }
        return Clock::time_point::min();
    }
    if (dirty && now >= run.deadline_) {
        if (db_.IsOpen()) {
            db_.error_ = 0;
            Drain(nullptr, options_.writeback_slice_files_);
            run.error_ = db_.error_;
        } else {
            run.error_ = EIO;
        }
        return nextTurn();
    }
    if (manual || now >= next) {
        if (manual) {
            admitted_gc_.store(target, std::memory_order_release);
        }
        bool more       = false;
        bool publishing = run.metadata_ || run.pending_ || db_.PendingWal();
        db_.error_      = 0;
        if (!db_.IsOpen()) {
            db_.Fail(EIO);
        } else if (run.error_) {
            db_.Fail(run.error_);
        } else if (manual && run.pending_) {
            Drain();
            run.error_ = db_.error_;
        }
        if (!run.pending_ && !db_.error_) {
            FlushMetadata();
            SealWal();
            if (publishing && !db_.error_) {
                /*
                 * Let queued readers observe the committed view before GC
                 * takes the same lock for a separate durable transaction.
                 */
                lock.unlock();
                std::this_thread::yield();
                lock.lock();
                db_.error_ = 0;
                if (!db_.IsOpen()) {
                    db_.Fail(EIO);
                }
            }

            /*
             * A writer may have appended another WAL group during the yield.
             * Its retired extents still belong to a recoverable older prefix.
             */
            if (!db_.error_ && !run.pending_ && !run.metadata_ && !db_.PendingWal()) {
                more = Collect();
            }
        }
        if (manual) {
            gc_error_ = db_.error_;
            completed_gc_.store(target, std::memory_order_release);
            completed_gc_.notify_all();

            /*
             * Give foreground writers a turn even under continuous GC requests.
             */
            lock.unlock();
            std::this_thread::yield();
            lock.lock();
        }
        /*
         * Work already found by the idle timer need not wait a full minute
         * for each slice. A zero interval keeps all follow-ups manual.
         */
        const auto delay = more ? std::min(interval, std::chrono::milliseconds(25)) : interval;
        next             = interval.count() ? Clock::now() + delay : never;
        return Clock::time_point::min();
    }

    /*
     * The semaphore remembers a signal sent after unlocking. Clear the
     * coalescing bit only after consuming its permit, then reread the counters.
     */
    auto deadline = dirty ? std::min(next, run.deadline_) : next;
    if (wal) {
        deadline = std::min(deadline, run.wal_deadline_);
    }
    if (metadata) {
        deadline = std::min(deadline, run.metadata_deadline_);
    }
    return deadline;
}

/**
 * @brief Wake and join the writer before releasing any borrowed state.
 */
void Engine::StopWriter() {
    {
        std::lock_guard lock(mutex_);
        buffered_.stopping_ = true;
        buffered_.Notify();
    }
    if (group_) {
        group_->Remove(*this);
    } else {
        buffered_.worker_.Join();
    }
}

/**
 * @brief Submit aligned pages to the content arena without publishing the new root.
 * @param file Sole active writer. Both source vectors survive rollback and replay.
 * @return True once the prefix and its references are staged in the private transaction.
 */
bool Engine::PreparePrefix(WriteRun& file) {
    /*
     * A private stream can outlive this call. Keep the WAL timer from
     * attempting a root rotation while that writer is still active.
     */
    if (db_.PendingWal()) {
        SealWal();
        if (db_.error_) {
            return false;
        }
    }
    if (!Begin()) {
        return false;
    }
    editing_ = true;
    Mutate([&] {
        auto info    = file.Head();
        info.size_   = static_cast<Number>(file.image_.size());
        info.source_ = 0;
        Publish(*this, file.path_, info);
        if (!db_.error_) {
            info.version_ = 0;
            FileEdit edit(*this, file.path_, info, false, &file.image_, file);
            edit.Flush();
            FlushContent(*this);
        }
    });
    editing_ = false;
    if (db_.error_) {
        Abort();
        return false;
    }

    /*
     * The odd epoch and pending flag prevent lock-free hits against a private
     * head. The original write deadline remains the publication deadline.
     */
    buffered_.prepared_ = true;
    return true;
}

/**
 * @brief Use idle writeback space as the continuation of a full cached file.
 * @param fd Validated writer when the image is active, otherwise rechecked here.
 * @param buffer Source borrowed until the call returns.
 * @param count Requested bytes within the writeback budget.
 * @param offset Logical start, already checked against the file limit.
 * @return True on acceptance. A false result with no error requests ordinary staging.
 */
bool Engine::StageWindow(int fd, const void* buffer, std::size_t count, Number offset) {
    auto&       group  = buffered_;
    auto&       file   = group.files_.front();
    const auto  span   = options_.page_size_;
    const auto  limit  = options_.writeback_bytes_;
    const auto  length = static_cast<Number>(count);
    const auto  size   = file.size_;
    const auto* source = static_cast<const unsigned char*>(buffer);

    /*
     * A clean window can be reactivated for overwrites. Descriptor reuse must
     * never authorize a different path, a read-only handle or synchronous I/O.
     */
    if (!group.pending_) {
        auto* handle = Lookup(*this, fd);
        if (!handle || handle->path_ != file.path_ || Synchronous(handle->flags_) ||
            (handle->flags_ & (O_WRONLY | O_RDWR)) == O_RDONLY || offset + length > size) {
            return false;
        }
        file.ResetWriter(fd);
        group.pending_ = true;
        if (options_.writeback_interval_ms_) {
            group.deadline_ = std::chrono::steady_clock::now() +
                              std::chrono::milliseconds(options_.writeback_interval_ms_);
            group.Notify();
        }
    }
    if (file.fd_ != fd) {
        return false;
    }
    if (file.Split() && file.linear_ < 0) {
        if (length > limit - group.bytes_ || offset + length > size) {
            return false;
        }
        Version working;
        working.size_ = size;
        FileEdit edit(*this, file.path_, working, false, &file.image_, file);
        if (edit.Pwrite(buffer, count, offset) < 0) {
            return false;
        }
    } else {
        /*
         * Only a new, uninterrupted, whole-page stream can hand its cached
         * prefix to the pager. A hole or a change in direction ends this run.
         */
        if (offset != size || offset % span || length % span ||
            length > options_.max_volume_size_ - committed_bytes_ - group.growth_) {
            return false;
        }
        if (!file.Split()) {
            if (size != limit || file.growth_ != size || file.bytes_ != size ||
                file.image_.size() != static_cast<std::size_t>(size) ||
                file.image_.capacity() > static_cast<std::size_t>(CacheLimit()) ||
                !PreparePrefix(file)) {
                return false;
            }
            file.linear_ = size;
            file.bytes_ = group.bytes_ = 0;
            file.Scratch().inputs_.reserve(static_cast<std::size_t>(limit));
        } else if (!group.prepared_ || length > limit - group.bytes_) {
            return false;
        }
        file.Scratch().inputs_.insert(file.Scratch().inputs_.end(), source, source + count);
        file.size_ += length;
        file.growth_ += length;
        group.growth_ += length;
    }
    file.bytes_ += length;
    group.bytes_ += length;
    return true;
}

/**
 * @brief Bound writeback by the live data in a repeatedly overwritten working set.
 * @param span Logical page width in bytes.
 */
void WriteBuffer::ReclaimOverwrites(Number span) {
    /*
     * Only inspect coverage under pressure. Each dirty interval and its
     * cell union independently bound the live bytes from above. Charging
     * the smaller bound preserves unaligned and cross-page edits without
     * forcing a commit for data that has already been overwritten.
     */
    const Number width = DirtyPage::CellSize(span);
    for (auto& file : files_) {
        if (file.packed_) {
            continue;
        }
        if (!file.image_.empty()) {
            Number charge = 0;
            for (const auto& page : file.Dirty()) {
                charge +=
                    std::min<Number>(page.end_ - page.start_, width * std::popcount(page.cells_));
                if (charge >= file.bytes_) {
                    break;
                }
            }
            if (charge < file.bytes_) {
                bytes_ -= file.bytes_ - charge;
                file.bytes_ = charge;
            }
            continue;
        }

        /*
         * Compact only complete, disjoint cells in increasing input order.
         * Sorted, unaligned and linear runs keep their original replay sources.
         * Locate validates all records, including writes since the last read.
         */
        if (!file.HasEdits()) {
            continue;
        }
        auto& state = file.Scratch();
        if (file.linear_ >= 0 || state.sorted_ || file.Locate(span, 0, 1) < 0) {
            continue;
        }

        /*
         * Avoid copying a long suffix for one obsolete record. When the
         * whole file already fits, prefer retaining it without an early sync.
         */
        const auto live = static_cast<std::size_t>(std::count_if(
            state.cells_.begin(), state.cells_.end(), [](auto pos) { return pos != 0; }));
        if (live == state.edits_.size() ||
            (file.bytes_ < file.size_ && live > state.edits_.size() * 15 / 16)) {
            continue;
        }
        constexpr auto kWidth = WriteRun::cell_bytes_;
        std::size_t    kept   = 0;
        for (auto item : state.edits_) {
            const auto cell = (item.page_ * span + item.start_) / kWidth;
            if (state.cells_[cell] != item.source_ + 1) {
                continue;
            }
            const auto pos = kept * kWidth;
            if (pos != item.source_) {
                auto* data = state.inputs_.data();
                std::memmove(data + pos, data + item.source_, kWidth);
                item.source_ = static_cast<std::uint32_t>(pos);
            }
            state.edits_[kept++] = item;
        }
        const auto released =
            static_cast<Number>((state.edits_.size() - kept) * (kWidth + sizeof(EditRecord)));
        state.inputs_.resize(kept * kWidth);
        state.edits_.resize(kept);
        state.indexed_ = 0;
        file.bytes_ -= released;
        bytes_ -= released;
    }
}

/**
 * @brief Keep intermediate hashes across image spills without enlarging the cache.
 * @param growth New logical bytes after checking the volume and file limits.
 * @return Unclaimed image allowance excluding the checkpoint table.
 */
Number Engine::ImageRoom([[maybe_unused]] Number growth) noexcept {
    const auto images = buffered_.images_;
#ifndef STRATA_NO_CACHE
    /*
     * A workspace acquires its grant incrementally. Ask for the last part
     * before filling it, while the index can still fit beside dirty images.
     * Avoid introducing an extra spill for small budgets or narrow streams.
     */
    const auto target = options_.cache_bytes_;
    if (growth && !payload_slices_.Active() && target >= (32 << 20) && images >= target / 2 &&
        bytes_ + buffered_.growth_ + growth >= target - target / 16 &&
        handles_.Active().size() > 1 && SliceRecord::Supports(options_.page_size_)) {
        const auto grant  = CacheLimit(target);
        const auto budget = std::min<Number>(grant / 32, 8 << 20);
        const auto free   = grant - images - budget;
        if (free >= 0 && budget >= options_.page_size_) {
            if (cached_ > free) {
                ClearImages();
            }
            read_cache_.Trim((free - cached_) / options_.page_size_);
            cached_ += payload_slices_.Reserve(budget);
        }
    }
    return CacheLimit() - images - payload_slices_.Charge();
#else
    return CacheLimit() - images;
#endif
}

/**
 * @brief Append a positioned write or use the normal transaction for an ineligible request.
 * @param fd Private writable description.
 * @param buffer Borrowed input bytes.
 * @param count Input length in bytes.
 * @param offset Nonnegative logical byte offset.
 * @return Accepted length or minus one with a sticky error.
 */
Number Engine::Stage(int fd, const void* buffer, std::size_t count, Number offset) {
    auto&      group  = buffered_;
    const auto limit  = static_cast<std::size_t>(options_.writeback_bytes_);
    const auto direct = [&]() -> Number {
        Drain();
        return db_.error_ ? -1 : Transfer(*this, fd, nullptr, buffer, count, offset, true, true);
    };
    if (group.error_) {
        return db_.Fail(group.error_);
    }
    if (!limit || batch_ || options_.log_wal_ || !count || !buffer || count > limit || offset < 0 ||
        offset > options_.max_file_size_ ||
        count > static_cast<std::uint64_t>(options_.max_file_size_ - offset)) {
        return direct();
    }

    /*
     * Reuse the validated descriptor without a metadata lookup on interleaved writes.
     * Truncation is a separate ordering boundary. Never reset the first writer's timer.
     */
    const auto end  = offset + static_cast<Number>(count);
    const auto span = options_.page_size_;
    for (;;) {
        auto& window = group.files_.front();
        /*
         * Preserve the private prefix of split streams. A normal single-file
         * random workload can reclaim overwritten cells just like a group.
         */
        if (group.pending_ && !window.Split() && count > limit - group.bytes_) {
            group.ReclaimOverwrites(span);
        }
        if (window.Split() || (group.pending_ && group.files_.size() == 1 &&
                               group.bytes_ == static_cast<Number>(limit) && !window.packed_ &&
                               !window.image_.empty())) {
            if (StageWindow(fd, buffer, count, offset)) {
                return static_cast<Number>(count);
            }
            Drain();
            if (db_.error_) {
                return -1;
            }
            group.Evict();
            continue;
        }
        WriteRun* file = nullptr;
        if (group.pending_) {
            if (group.files_.front().shrinking_ || count > limit - group.bytes_) {
                Drain(nullptr, options_.writeback_slice_files_, true);
                if (db_.error_) {
                    return -1;
                }
                continue;
            }
            file = group.Writer(fd);
        }

        /*
         * Validate each new descriptor before sharing its path's pending head.
         * A writer switch alone is not a durability boundary. Append still
         * resolves EOF under this same volume lock.
         */
        Handle* handle = nullptr;
        Version original;
        if (!file) {
            handle = Lookup(*this, fd);
            if (!handle || (handle->flags_ & (O_WRONLY | O_RDWR)) == O_RDONLY) {
                return db_.Fail(EBADF);
            }
            if (Synchronous(handle->flags_) || !handle->path_.starts_with('/')) {
                return direct();
            }
            file = group.Find(handle->path_, &handle->slot_);
            if (!file) {
                if (group.pending_ &&
                    group.files_.size() >= static_cast<std::size_t>(options_.writeback_files_)) {
                    /*
                     * Reaching the file limit is also memory pressure. Append
                     * the same recoverable WAL group used for a byte spill.
                     */
                    Drain(nullptr, options_.writeback_slice_files_, true);
                    if (db_.error_) {
                        return -1;
                    }
                    continue;
                }
#ifndef STRATA_NO_CACHE
                if (!handle->location_.Lookup(original, PageEpoch()))
#endif
                {
                    original = Get(*this, handle->path_);
                }
                if (db_.error_) {
                    return -1;
                }
                if (!original.key_.empty() || IsDirectory(original)) {
                    return direct();
                }
            }
        }

        /*
         * Charge logical extension across all files before accepting a byte. A sparse
         * gap or a quota error goes through the checked immediate path.
         */
        const auto size   = file ? file->size_ : original.size_;
        const auto growth = std::max<Number>(0, end - size);
        if (offset > size || growth > options_.max_volume_size_ - bytes_ - group.growth_) {
            return direct();
        }
        /*
         * Accept independently compressed replacements for large writer sets.
         * Probe each incoming image once. Never rescan or recompress the whole
         * pending group under pressure. Smaller sets keep their direct memcpy.
         */
        bool pack = false;
#ifndef STRATA_NO_COMPRESSION
        if (options_.compression_ && options_.zstd_ && !offset && end == size && size <= span &&
            size >= 1024 && size <= 16384 &&
            (file ? file->packed_ : group.files_.size() >= 16384)) {
            const ByteView input(static_cast<const unsigned char*>(buffer), count);
            if (!codec_.Encode(input, compressed_, options_)) {
                pack = !compressed_.empty() && compressed_.size() <= count / 2;
            }
        }
#endif

        /*
         * A partial edit needs a mutable image. Expand just this writer when
         * both grants allow it. Keep the packed source intact until decoding
         * succeeds, including on ENOSPC retries.
         */
        if (file && file->packed_ && !pack) {
            const auto extra = size - static_cast<Number>(file->image_.size());
            if (size - file->bytes_ + static_cast<Number>(count) >
                    static_cast<Number>(limit) - group.bytes_ ||
                group.images_ + extra + growth > CacheLimit(group.images_ + extra + growth)) {
                Drain();
                if (db_.error_) {
                    return -1;
                }
                continue;
            }
            Bytes plain(size);
            if (ReadImage(*file, plain.data(), plain.size(), 0)) {
                return -1;
            }
            file->image_.swap(plain);
            file->packed_          = false;
            const auto cell        = DirtyPage::CellSize(span);
            file->Dirty(1).front() = {
                0, static_cast<std::uint32_t>(size), (1ULL << ((size + cell - 1) / cell)) - 1};
            group.images_ += extra;
            group.bytes_ += size - file->bytes_;
            file->bytes_ = size;
            if (cached_ > CacheLimit() - group.images_) {
                ClearImages();
            }
#ifndef STRATA_NO_CACHE
            read_cache_.Trim((CacheLimit() - cached_ - group.images_) / span);
#endif
        }
        if (group_ && (!file || !file->image_.empty())) {
            CacheLimit(group.images_ + cached_ + (file ? growth : end));
        }
        if (pack && static_cast<Number>(compressed_.size()) >
                        CacheLimit() - group.images_ +
                            (file ? static_cast<Number>(file->image_.size()) : 0)) {
            Drain();
            if (db_.error_) {
                return -1;
            }
            continue;
        }
        const auto room = ImageRoom(growth);
        const bool dense =
            pack || (file ? !file->image_.empty()
                          : (end <= room && size <= room &&
                             ((!offset && end >= size) || cache_.contains(handle->path_))));
        const bool aligned = !dense && offset % span == 0 && count % span == 0;
        const bool linear  = aligned && offset == size && (!file || file->linear_ >= 0);
        const auto pages   = (offset % span + count - 1) / span + 1;
        const auto prefix  = file && file->linear_ >= 0 ? file->Scratch().inputs_.size() / span : 0;

        /*
         * No later edit can shadow the last unsorted fragment. Reusing its
         * bytes keeps sparse overwrite traffic within the original charge
         * without changing its source offsets or the cell index.
         */
        auto*      recent = file && !dense && !linear ? file->Recent(span, offset, count) : nullptr;
        const auto cost   = recent            ? 0
                            : dense || linear ? count
                                              : count + (prefix + pages) * sizeof(EditRecord);
        if (cost > limit) {
            return direct();
        }
        if (cost > count && cost > limit - group.bytes_) {
            group.ReclaimOverwrites(span);
        }
        /*
         * A resumed append can own an already committed prefix. Its image
         * grant can fill before the dirty-byte limit. Both are pressure
         * events and must share the same bounded publication policy.
         */
        if (cost > limit - group.bytes_ || (dense && growth > room)) {
            Drain(nullptr, options_.writeback_slice_files_, true);
            if (db_.error_) {
                return -1;
            }
            continue;
        }

        /*
         * Interleaved complete overwrites can turn a short slice into one
         * transaction spanning every file. Preserve the earlier image only
         * when the later one crosses a slice and both fit existing budgets.
         * Keep partial edits, extensions, shared writers and small groups
         * on the dependency-closed path.
         */
        const auto slice     = static_cast<std::size_t>(options_.writeback_slice_files_);
        const auto slotBytes = pack ? static_cast<Number>(compressed_.size()) : size;
        bool       newSlot   = !file;
        if (file && dense && !offset && end == size && size <= span && !file->growth_ &&
            file->identity_ && file->fd_ == fd && file->second_ < 0 && slice &&
            group.files_.size() >= std::max<std::size_t>(slice, 256) &&
            static_cast<std::size_t>(file - group.files_.data()) / slice <
                group.files_.size() / slice &&
            slotBytes <= CacheLimit(group.images_ + slotBytes) - group.images_) {
            if (group.files_.size() >= static_cast<std::size_t>(options_.writeback_files_)) {
                Drain(nullptr, slice, true);
                if (db_.error_) {
                    return -1;
                }
                continue;
            }
            file    = &group.Advance(*file);
            newSlot = true;
            if (handle) {
                handle->slot_ = group.files_.size() - 1;
            }
        }

        /*
         * Extract the old image exactly once. A stream growing beyond the cache can
         * reuse its allocation for the suffix without retaining a stale base image.
         */
        if (!file) {
            if (options_.writeback_interval_ms_ && StartWorker() < 0) {
                return -1;
            }
            const bool first = !group.pending_;
            file             = first ? &group.files_.front() : &group.files_.emplace_back();
            handle->slot_    = group.files_.size() - 1;
            group.writers_[static_cast<unsigned>(fd) % group.writers_.size()] = handle->slot_;
            file->ClearDirty();
            file->ClearEdits();
            file->ResetWriter(fd);
            file->path_ = handle->path_;
            group.IndexLast();
            file->Capture(original);
            if (dense && snapshot_ && original.version_ <= snapshot_ && baseline_ == snapshot_) {
                const auto frame = encoded_.find(handle->path_);
                if (frame != encoded_.end() && frame->second.head_.version_ == original.version_) {
                    file->base_hash_ = frame->second.fingerprint_;
                }
#ifndef STRATA_NO_CACHE
                else if (
                    handle->location_.size_ == size && handle->location_.epoch_ == PageEpoch()) {
                    file->base_hash_ = handle->location_.fingerprint_;
                }
#endif
            }
#ifndef STRATA_NO_CACHE
            if (dense && snapshot_ && original.version_ > snapshot_ && baseline_ == snapshot_ &&
                handle->location_.version_ == original.version_ &&
                handle->location_.epoch_ == PageEpoch()) {
                file->baseline_tag_ = handle->location_.baseline_tag_;
            }
#endif
            if (auto image = cache_.extract(handle->path_)) {
                cached_ -= image.mapped().size();
                if (dense && !pack) {
                    file->image_ = std::move(image.mapped());
                    group.images_ += size;
                } else if (linear && image.mapped().capacity() <= limit) {
                    file->Scratch().inputs_ = std::move(image.mapped());
                    file->Scratch().inputs_.clear();
                }
            }
            if (linear) {
                file->linear_ = offset;
            }
        }

        /*
         * Charge each new slot from its own admission. Once a prefix has
         * committed, the next writer must not inherit a deadline belonging
         * to an earlier group. A rewrite inside a slot retains its deadline.
         */
        if (newSlot && options_.writeback_interval_ms_) {
            file->deadline_ = std::chrono::steady_clock::now() +
                              std::chrono::milliseconds(options_.writeback_interval_ms_);
        }
        if (!group.pending_) {
            group.pending_ = true;
            if (options_.writeback_interval_ms_) {
                group.deadline_ = file->deadline_;
                group.Notify();
            }
        }

        /*
         * Dense edits overwrite their final bytes. Consecutive whole-page appends
         * need only an origin and length until a random edit breaks the stream.
         */
        if (pack) {
            group.images_ -= static_cast<Number>(file->image_.size());
            group.bytes_ -= file->bytes_;
            file->bytes_  = 0;
            file->packed_ = true;
            file->image_  = Bytes(compressed_.begin(), compressed_.end());
            group.images_ += static_cast<Number>(file->image_.size());
            if (cached_ > CacheLimit() - group.images_) {
                ClearImages();
            }
#ifndef STRATA_NO_CACHE
            read_cache_.Trim((CacheLimit() - cached_ - group.images_) / span);
#endif
        } else if (dense) {
            /*
             * Reserve once for a sustained stream. Never give a small first
             * write or every writer in a mixed group the entire volume budget.
             */
            constexpr Number kStream = 4 << 20;
            if (group.files_.size() == 1 && size > 0 && size < kStream && end >= kStream &&
                offset == size && file->growth_ == size && file->bytes_ == size && count >= 4096) {
                /*
                 * A workspace normally grows its grant one MiB at a time. Ask for at
                 * most one block of headroom on a sustained stream so appending
                 * after a flush need not copy the entire power-of-two prefix.
                 * The shared pool may grant less when other writers need space.
                 */
                const auto target =
                    std::min({options_.block_size_, options_.writeback_bytes_, 4 * kStream});
                const auto room = CacheLimit(target) - group.images_ + size;
                file->image_.reserve(std::min(room, options_.writeback_bytes_));
            }
            /*
             * A complete overwrite after reopen needs no base read. Count the
             * resident image separately from logical growth for this case.
             */
            const auto resident = static_cast<Number>(file->image_.size());
            Version    working;
            working.size_ = resident;
            FileEdit edit(*this, file->path_, working, false, &file->image_, *file);
            if (edit.Pwrite(buffer, count, offset) < 0) {
                return -1;
            }
            const auto acquired = static_cast<Number>(file->image_.size()) - resident;
            group.images_ += acquired;
            if (acquired) {
                const auto remaining = CacheLimit() - group.images_;
                if (cached_ > remaining) {
                    ClearImages(remaining);
                }
#ifndef STRATA_NO_CACHE
                read_cache_.Trim((remaining - cached_) / span);
#endif
            }
        } else if (recent) {
            std::memcpy(recent, buffer, count);
        } else {
            auto& state = file->Scratch();
            if (!linear) {
                file->IndexStream(span);
                file->linear_ = -1;
                for (std::size_t pos = 0; pos < count;) {
                    const auto absolute = offset + static_cast<Number>(pos);
                    const auto start    = static_cast<std::uint32_t>(absolute % span);
                    const auto length   = static_cast<std::uint32_t>(
                        std::min<std::size_t>(span - start, count - pos));
                    state.edits_.push_back(
                        {absolute / span,
                         start,
                         static_cast<std::uint32_t>(state.inputs_.size() + pos),
                         length});
                    pos += length;
                }
            }
            const auto* data = static_cast<const unsigned char*>(buffer);
            state.inputs_.insert(state.inputs_.end(), data, data + count);
        }
        if (handle && file->fd_ != fd) {
            if (!file->Owns(fd)) {
                file->Join(fd);
            }
            group.writers_[static_cast<unsigned>(fd) % group.writers_.size()] = handle->slot_;
        }

        /*
         * A retry must never publish a later overwrite ahead of the slots
         * already present when we accepted that overwrite.
         */
        file->followers_ = static_cast<std::uint32_t>(&group.files_.back() - file);
        file->size_ += growth;
        file->growth_ += growth;
        const auto charge = pack ? std::max(compressed_.size(), (count + 3) / 4) : cost;
        file->bytes_ += charge;
        group.growth_ += growth;
        group.bytes_ += charge;
        return static_cast<Number>(count);
    }
}

/**
 * @brief Commit a group, keeping every source buffer intact until publication succeeds.
 * @param only Optional writer to drain on close.
 * @param target Preferred number of files, zero to drain the entire buffer.
 * @param pressure Permit a recoverable grouped WAL append at the memory limit.
 */
void Engine::Drain(WriteRun* only, std::size_t target, bool pressure) {
    auto& group = buffered_;
    if (!group.pending_ || db_.error_) {
        return;
    }
    if (only && group.predecessors_) {
        only = group.Coalesce(only);
    }
    auto& first = group.files_.front();
    if (first.shrinking_) {
        Resize(*this, first.path_, first.size_);
        if (!db_.error_) {
            first.shrinking_ = false;
            first.ResetWriter(-1);
            group.error_   = 0;
            group.bytes_   = 0;
            group.pending_ = false;
        }
        return;
    }

    /*
     * The database transaction spans every file. Keep distinct revision numbers
     * for copy-on-write ownership and change tracking. Nothing leaves the buffer
     * until the payload and references have one recoverable publication point.
     */
    const bool continuing = first.Split() && first.linear_ >= 0;
#ifndef STRATA_NO_PERF
    const auto beginDrain = Timestamp();
#endif

    /*
     * A capacity ceiling requires unrestricted best fit. Private streams,
     * explicit WAL and non-LOG writers keep their own publication rules.
     */
    const bool wide = target && group.files_.size() > target && group.files_.size() >= 4096;

    /*
     * A lone growing stream may also exhaust the grant when its cached
     * prefix is larger than its outstanding append. Keep private split
     * writers and non-extending single-file edits on their existing path.
     */
    const bool stream  = pressure && !first.Split() && first.growth_ > 0 &&
                         first.bytes_ == first.growth_ && first.growth_ >= options_.page_size_;
    Number     reserve = 0;
    if ((pressure || wide) && (group.files_.size() > 1 || stream) && !only && !group.prepared_ &&
        !continuing && options_.metadata_backend_ == MetadataBackend::LOG &&
        !options_.unsafe_no_sync_ && !options_.log_wal_ &&
        options_.spill_wal_bytes_ >= options_.writeback_bytes_ && !Backing(db_).limit_) {
        reserve = std::min<Number>(options_.spill_wal_bytes_, 4 * options_.writeback_bytes_);
    }
    /*
     * Wide timed slices can reuse the sequential spill allocator. Only a
     * pressure-triggered commit may defer its publication behind the WAL.
     */
    const auto spill = pressure ? reserve : 0;
#ifndef STRATA_NO_CACHE
    const bool isolated = !continuing && !group.prepared_ && !group.metadata_ &&
                          group.names_.empty() && !batch_ && !projecting_ && !collecting_;
    const auto before   = epoch_.load(std::memory_order_relaxed);
#endif
    if (!group.prepared_ && !(continuing ? PreparePrefix(first) : Begin(spill))) {
        return;
    }
    if (reserve) {
        ReserveSpill(*this, reserve);
        if (db_.error_) {
            Abort();
            return;
        }
    }
    const auto prefixVersion = seq_;
    auto       files         = only ? std::span<WriteRun>(only, 1)
                                    : std::span<WriteRun>(group.files_).first(group.Prefix(target));
#ifndef STRATA_NO_CACHE
    ReadCache prior;
    auto&     last = files.back();
    if ((last.linear_ >= 0 || last.HasEdits()) && last.path_ == read_cache_.path_ &&
        last.version_ == read_cache_.version_) {
        read_cache_.DetachRange(prior);
    }
#endif
    /*
     * Stage new predecessor revisions outside the pending slots. A failed
     * transaction leaves all buffered versions available for an exact retry.
     */
    std::vector<std::tuple<std::size_t, Number, std::uint32_t>> successors;
    group.MarkParents(files);
    editing_ = true;
    for (std::size_t i = 0; i < files.size(); ++i) {
        auto& file = files[i];
        if (file.successor_ && i + file.successor_ < files.size()) {
            /*
             * A later image in this same atomic publication already owns
             * every byte. Never create an intermediate revision for it.
             */
            continue;
        }
        file.IndexStream(options_.page_size_);
        PageLocation location;
        Mutate([&] {
            auto info = file.Head();
            if (continuing) {
                info.version_ = prefixVersion;
            }

            /*
             * Ordinary writeback slots retain the descriptor's live head.
             * Namespace changes drain these slots first. A private stream
             * prefix, however, has already installed a different head.
             */
            auto original = file.Head();
            original.size_ -= file.growth_;
            /*
             * A complete single-page replacement owns every byte. Preserve
             * the pinned predecessor in place and give the new revision its
             * own map, without cloning then detaching the old segment.
             */
            const bool replace =
                file.packed_ ||
                (!continuing && (original.version_ <= snapshot_ || file.baseline_tag_) &&
                 original.size_ && file.size_ <= options_.page_size_ &&
                 file.image_.size() == static_cast<std::size_t>(file.size_));
            if (replace) {
                if (file.packed_) {
                    page_.resize(file.size_);
                    if (ReadImage(file, page_.data(), page_.size(), 0)) {
                        return;
                    }
                }
                const auto& image       = file.packed_ ? page_ : file.image_;
                const auto  fingerprint = Fingerprints<1>(image, image.size()).front();
                /*
                 * The first edit can prove a difference from its captured
                 * predecessor. Later edits need a retained proof against the
                 * same snapshot, even if the live file has changed size.
                 */
                const bool firstEdit = original.version_ <= snapshot_;
                const auto tag =
                    firstEdit ? static_cast<std::uint32_t>(file.base_hash_) : file.baseline_tag_;
                const bool changed = firstEdit
                                         ? original.size_ != file.size_ ||
                                               (file.base_hash_ && fingerprint != file.base_hash_)
                                         : tag && tag != static_cast<std::uint32_t>(fingerprint);
                info.version_      = 0;
                Publish(*this, file.path_, info, {}, &original, changed);
                if (!db_.error_) {
                    const auto frame = file.packed_ ? ByteView(file.image_) : ByteView{};
                    location = StoreReplacement(*this, file.path_, image, fingerprint, frame);
                    if (changed && snapshot_ && baseline_ == snapshot_ && !projecting_) {
                        location.baseline_tag_ = tag;
                    }
                }
            } else {
                Publish(*this, file.path_, info, {}, continuing ? nullptr : &original);
                info.version_ = 0;
                FileEdit edit(
                    *this,
                    file.path_,
                    info,
                    false,
                    continuing || file.image_.empty() ? nullptr : &file.image_,
                    file);
                if (!db_.error_) {
                    edit.Flush();
                }
            }
#ifndef STRATA_NO_CACHE
            if (isolated && !db_.error_) {
                /*
                 * Every ordinary writer captured its identity and size. A
                 * multi-page head can skip a path lookup without providing a
                 * direct extent. The generation still expires on any rebind.
                 */
                if (file.size_ > 0 && file.size_ <= UINT32_MAX && file.identity_) {
                    info.version_ = seq_;
                    location.Capture(info, open_index_.Generation(before));
                } else {
                    location = {};
                }
                open_index_.Stage(*this, file.path_, location);
            }
#endif
            if (!db_.error_) {
                /*
                 * A following file has a different owner even if its allocation
                 * happens to be adjacent. End the borrowed span before switching.
                 */
                if (!borrowed_.empty()) {
                    FlushContent(*this);
                }

                /*
                 * Only the final sibling in this transaction needs to advance
                 * its ancestors. Every file still receives a distinct revision.
                 */
                if (!db_.error_ && file.touch_parent_) {
                    Touch(*this, file.path_, i + 1 == files.size());
                }
            }
        });
        if (db_.error_) {
            break;
        }
        if (file.successor_) {
            successors.emplace_back(i + file.successor_, seq_, location.baseline_tag_);
        }
    }
    editing_        = false;
    group.prepared_ = false;
#ifndef STRATA_NO_PERF
    const auto beginFinish = Timestamp();
#endif
    Finish(false, spill != 0);
#ifndef STRATA_NO_PERF
    if (current_profile) {
        auto& profile = *current_profile;
        ++profile.batches_;
        profile.batch_files_ += files.size();
        profile.peak_batch_ = std::max<std::uint64_t>(profile.peak_batch_, files.size());
        profile.materialize_ += beginFinish - beginDrain;
        profile.finish_ += Timestamp() - beginFinish;
    }
#endif
    if (db_.error_) {
        /*
         * Recreate implicit stream indexes on retry. Their source data is unchanged.
         */
        for (auto& file : files) {
            if (file.linear_ >= 0) {
                file.ClearEdits(true);
            }
        }
        return;
    }

    /*
     * Keep the two allocations in place for sequential reads and scattered
     * overwrites. Any unrelated mutation reclaims the writeback allocation.
     */
    if (first.Split()) {
        first.version_ = seq_;
        first.ResetWriter(-1);
        first.bytes_ = first.growth_ = 0;
        first.linear_                = -1;
        first.ClearEdits(true);
        first.ClearDirty();
        group.bytes_ = group.growth_ = 0;
        group.error_                 = 0;
        group.pending_               = false;
        return;
    }

#ifndef STRATA_NO_CACHE
    if (isolated) {
        open_index_.Commit(*this, before);
    }
#endif

    /*
     * Rebase all later images of a split path on the actual committed
     * revision. Only carry a baseline proof established by this commit.
     * Keep the last slot's size and any subsequent extension intact.
     */
    for (const auto& [start, revision, tag] : successors) {
        auto index = start;
        for (;;) {
            auto& later         = group.files_[index];
            later.version_      = revision;
            later.base_hash_    = 0;
            later.baseline_tag_ = tag;
            if (!later.successor_) {
                break;
            }
            index += later.successor_;
        }
    }

    /*
     * Return owned images only after commit. Sparse range caching tracks one
     * revision, so only the last file can supply its new range.
     */
    for (auto& file : files) {
        group.growth_ -= file.growth_;
        group.bytes_ -= file.bytes_;
        if (file.packed_ || file.successor_) {
            group.images_ -= static_cast<Number>(file.image_.size());
            if (file.successor_) {
                --group.predecessors_;
                file.successor_ = 0;
            }
            file.packed_ = false;
        } else if (!file.image_.empty()) {
            group.images_ -= file.size_;
            if (cached_ > CacheLimit() - group.images_ - file.size_) {
                ClearImages(CacheLimit() - group.images_ - file.size_);
            }
            cached_ += file.image_.size();
            cache_.emplace(file.path_, std::move(file.image_));
        }
    }
#ifndef STRATA_NO_CACHE
    const auto budget = CacheLimit() - cached_ - group.images_;
    read_cache_.Trim(budget / options_.page_size_);
    if (last.HasEdits() && last.Scratch().sorted_ == last.Scratch().edits_.size()) {
        read_cache_.Remember(
            prior,
            last.path_,
            seq_,
            last.Scratch().edits_,
            last.Scratch().inputs_,
            budget,
            options_.page_size_);
        read_cache_.MergeRange(prior, budget, options_.page_size_);
    }
#endif
    if (only && group.files_.size() > 1) {
        group.Remove(*only);
        return;
    }
    if (files.size() < group.files_.size()) {
        /*
         * Rebuild slot links only after publication. Hints are checked against
         * the descriptor or path on every lookup. Use the oldest remaining
         * deadline. A new writer cannot extend another writer's lifetime.
         */
        group.files_.erase(group.files_.begin(), group.files_.begin() + files.size());
        group.deadline_ = group.files_.front().deadline_;
        group.paths_.clear();
        group.IndexLast();
        group.error_ = 0;
        return;
    }
    group.paths_.clear();
    group.files_.resize(1);
    first.ResetWriter(-1);
    first.bytes_ = first.growth_ = 0;
    first.linear_                = -1;
    first.image_.clear();
    first.ClearDirty();
    first.ClearEdits();
    group.error_   = 0;
    group.pending_ = false;
}

}
