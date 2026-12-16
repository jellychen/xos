/**
 * @file collection.cc
 * @brief Bounded background reclamation and coalesced asynchronous requests.
 */

#include "engine.h"

#include "arena.h"
#include "container.h"
#include "history.h"
#include "links.h"

#include <algorithm>
#include <thread>

namespace XOS::Strata {

using namespace Detail;

namespace Detail {
namespace {

/**
 * @brief Inspect remaining work without publishing changes or starting a new pass.
 * @param engine Attached volume under its writer lock.
 * @return True when a new request can advance writeback or reclamation.
 */
bool MoreWork(Engine& engine) {
    return engine.buffered_.pending_ || engine.buffered_.metadata_ || engine.db_.PendingWal() ||
           HasExpired(engine) || HasDiscarded(engine) || PackPending(engine) ||
           Backing(engine.db_).trim_pending_ ||
           (engine.options_.reclaim_pages_ && engine.db_.FreePages()) ||
           engine.db_.CanRelocate(std::min<Number>(128, engine.options_.reclaim_pages_));
}

}
}

/**
 * @brief Post a maintenance request without blocking for the worker's writeback.
 * @return Zero when queued, or minus one with errno. Concurrent requests may coalesce.
 */
int Volume::TriggerGc() {
    return TriggerMaintenance();
}

/**
 * @brief Queue a writeback and bounded maintenance pass on the shared worker.
 * @return Zero on submission or minus one with errno.
 */
int Volume::TriggerMaintenance() {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    auto& engine = *engine_;
    if (engine.failed_.load(std::memory_order_acquire)) {
        errno = EBADF;
        return -1;
    }
    auto& worker = engine.buffered_;
    if (!worker.started_.load(std::memory_order_acquire)) {
        if (engine.ViewCall([&] { return engine.StartWorker(); }, true) < 0) {
            return -1;
        }
    }

    return engine.PostMaintenance();
}

/**
 * @brief Publish a manual maintenance generation to an initialized worker.
 * @return Zero or minus one with errno.
 */
int Detail::Engine::PostMaintenance() {
    /*
     * Release publishes the request before signaling. No volume lock or queue
     * allocation is required once the worker has started.
     */
    auto generation = requested_gc_.load(std::memory_order_acquire);
    do {
        if (generation & Detail::Engine::closing_bit_) {
            errno = exit_.load(std::memory_order_acquire) == ExitState::CLOSED ? EBADF : EBUSY;
            return -1;
        }
        /*
         * Join a queued request. A request posted after the worker captured
         * its inputs needs one subsequent turn, since the foreground could
         * already have admitted new writes. At most one such turn is queued.
         */
        if (generation > admitted_gc_.load(std::memory_order_acquire)) {
            return 0;
        }
        if (generation == Detail::Engine::closing_bit_ - 1) {
            errno = EOVERFLOW;
            return -1;
        }
    } while (!requested_gc_.compare_exchange_weak(
        generation, generation + 1, std::memory_order_release, std::memory_order_relaxed));
    buffered_.Notify();
    return 0;
}

/**
 * @brief Wait for the manual collection requests already queued at entry.
 * @return Zero on completion or minus one with errno if the pass failed.
 */
int Volume::WaitForGc() {
    return WaitForMaintenance();
}

/**
 * @brief Wait until the worker has handled the requests submitted before entry.
 * @param more Optional indication that another bounded pass can make progress.
 * @return Zero on completion or minus one with errno.
 */
int Volume::WaitForMaintenance(bool* more) {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    auto&      engine = *engine_;
    const auto target =
        engine.requested_gc_.load(std::memory_order_acquire) & ~Detail::Engine::closing_bit_;
    std::unique_lock lock(engine.mutex_);
    if (!engine.db_.IsOpen() || engine.batch_ || engine.editing_) {
        errno = engine.db_.IsOpen() ? EBUSY : engine.gc_error_ ? engine.gc_error_ : EBADF;
        return -1;
    }
    while (true) {
        auto done = engine.completed_gc_.load(std::memory_order_acquire);
        if (done >= target) {
            break;
        }
        lock.unlock();
        engine.completed_gc_.wait(done, std::memory_order_acquire);
        lock.lock();
    }
    if (engine.gc_error_) {
        errno = engine.gc_error_;
        return -1;
    }
    if (more) {
        return engine.ViewCall(
            [&] {
                *more = Detail::MoreWork(engine);
                return 0;
            },
            true);
    }
    return 0;
}

/**
 * @brief Execute one logical compaction stage and release the engine lock.
 * @param more Receives the continuation indication if successful.
 * @return Zero for one completed slice or minus one with errno set.
 */
int Volume::Compact(bool& more) {
    more = false;
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    auto& engine = *engine_;
    return engine.Run(
        [&] {
            auto& db = engine.db_;
            if (engine.batch_) {
                return db.Fail(EBUSY);
            }

            /*
             * Explicit callers and the scheduler use the same resume offsets.
             * Never interleave a relocation with an unsealed durability group.
             */
            more = true;
            if (engine.buffered_.pending_) {
                engine.Drain();
            } else if (engine.buffered_.metadata_) {
                engine.FlushMetadata();
            } else if (db.PendingWal()) {
                engine.SealWal();
            } else if (
                HasExpired(engine) || HasDiscarded(engine) || PackPending(engine) ||
                Backing(db).trim_pending_) {
                engine.Collect();
            } else {
                /*
                 * Branch-name reuse remains an explicit user decision. Timer GC
                 * must never release a reserved branch name behind the caller.
                 */
                Row        row;
                const Data retired(Table::RETIRED_BRANCH);
                if (engine.branched_ && db.Read(retired, row, 1, retired)) {
                    engine.Change([&] {
                        unsigned remaining = 64;
                        db.Scan(retired, [&](const Row& entry) {
                            db.Erase(entry.Key());
                            return !db.error_ && --remaining;
                        });
                    });
                } else if (!db.error_) {
                    const auto before = db.FreePages();
                    if (Reclaim(128) < 0) {
                        return -1;
                    }
                    const auto after = db.FreePages();
                    more             = Backing(db).trim_pending_ || (after && after < before) ||
                                       db.CanRelocate(128);
                }
            }
            return 0;
        },
        true,
        true,
        true,
        true);
}

/**
 * @brief Preserve the blocking completion contract while yielding between durable slices.
 * @return Zero on completion or minus one with errno set.
 */
int Volume::Compact() {
    bool more = false;
    do {
        if (Compact(more) < 0) {
            return -1;
        }
        if (more) {
            std::this_thread::yield();
        }
    } while (more);
    return 0;
}

namespace Detail {

/**
 * @brief Preserve the old root until the new metadata and end offsets are committed.
 * @param pages Input budget in 8 KiB units, zero for a full checkpoint.
 * @return Zero on success or minus one on a storage error.
 */
int Engine::Vacuum(Number pages) {
    if (db_.error_ || !Begin()) {
        return -1;
    }
    if (!db_.Check(db_.Vacuum(pages))) {
        Abort();
        return -1;
    }
    auto& host           = Backing(db_);
    host.trim_on_commit_ = tail_;
    const auto status    = db_.End(true);
    host.trim_on_commit_ = -1;
    if (!db_.Check(status) || !db_.Check(db_.Begin(false))) {
        if (db_.error_ == ENOSPC && db_.CanUndoPublication()) {
            Abort();
            return -1;
        }
        Disconnect();
    } else {
        db_.Check(Backing(db_).Trim(tail_));
    }
    ++epoch_;
    return 0;
}

/**
 * @brief Advance one retirement, relocation or metadata stage with a bounded search.
 * @return True when another stage can advance the current work.
 */
bool Engine::Collect() {
    /*
     * Expiration and segment queues persist their own progress. Keep these
     * transactions separate from copying payloads or folding cold index runs.
     */
    if (HasExpired(*this)) {
        Change([&] { CollectExpired(*this, 64); });
    } else if (HasDiscarded(*this)) {
        const auto limit = options_.reclaim_segments_;
        Change([&] { CollectDiscarded(*this, limit ? std::min<Number>(limit, 8) : 8); });
    } else if (PackPending(*this)) {
        Pack(*this);
    } else if (db_.CanRelocate(std::min<Number>(128, options_.reclaim_pages_))) {
        if (Vacuum(std::min<Number>(128, options_.reclaim_pages_)) < 0) {
            return false;
        }
    } else if (options_.reclaim_pages_ && db_.FreePages()) {
        collecting_ = true;
        Change([] {});
        collecting_ = false;
    }
    if (db_.IsOpen() && !db_.error_) {
        db_.Check(Backing(db_).Trim(committed_tail_));
    }
    return db_.IsOpen() && !db_.error_ && MoreWork(*this);
}

}

}
