/**
 * @file shutdown.cc
 * @brief Checked terminal shutdown on the existing per-volume writeback worker.
 */

#include "engine.h"

namespace XOS::Strata {

/**
 * @brief Seal the queue after all admitted mutations and wake the volume worker.
 * @return Zero for an accepted request, or minus one with errno.
 */
int Volume::RequestShutdown() {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    auto& engine = *engine_;
    auto  state  = GetExitState();
    if (state == ExitState::CLOSING || state == ExitState::CLOSED) {
        return 0;
    }
    std::lock_guard lock(engine.mutex_);
    state = GetExitState();
    if (state == ExitState::CLOSING || state == ExitState::CLOSED) {
        return 0;
    }
    if (!engine.db_.IsOpen()) {
        errno = engine.exit_error_ ? engine.exit_error_ : EBADF;
        return -1;
    }
    std::lock_guard ownership(engine.ownership_);
    if (engine.owners_ > 1 || engine.leased_ || engine.batch_ || engine.editing_) {
        errno = EBUSY;
        return -1;
    }
    if (engine.options_.unsafe_no_sync_) {
        errno = ENOTSUP;
        return -1;
    }
    engine.db_.error_ = 0;
    if (engine.StartWorker() < 0) {
        errno = engine.db_.error_;
        return -1;
    }

    /*
     * The high bit closes the lock-free maintenance admission race. Every earlier
     * successful post is counted and handled before final synchronization.
     */
    engine.requested_gc_.fetch_or(Detail::Engine::closing_bit_, std::memory_order_acq_rel);
    engine.exit_.store(ExitState::CLOSING, std::memory_order_release);
    engine.buffered_.Notify();
    return 0;
}

/**
 * @brief Join a successful shutdown, leaving recoverable write buffers intact on failure.
 * @return Zero once closed, or minus one with the original shutdown errno.
 */
int Volume::WaitForShutdown() {
    if (!engine_) {
        errno = ENOMEM;
        return -1;
    }
    auto& engine = *engine_;
    engine.exit_.wait(ExitState::CLOSING, std::memory_order_acquire);
    std::lock_guard lock(engine.mutex_);
    if (GetExitState() != ExitState::CLOSED) {
        errno = GetExitState() == ExitState::FAILED ? engine.exit_error_ : EINVAL;
        return -1;
    }

    /*
     * Only the successful worker publishes CLOSED. It releases this mutex on
     * return, so joining here can never wait on a thread that needs the lock.
     */
    engine.buffered_.worker_.Join();
    return 0;
}

/**
 * @brief Complete or retry an orderly shutdown from a thread allowed to block.
 * @return Zero on durable closure, otherwise minus one with errno.
 */
int Volume::Shutdown() {
    return RequestShutdown() < 0 ? -1 : WaitForShutdown();
}

/**
 * @brief Poll the lifecycle without waiting for the volume mutex or storage.
 * @return Last published exit state.
 */
ExitState Volume::GetExitState() const noexcept {
    return engine_ ? engine_->exit_.load(std::memory_order_acquire) : ExitState::FAILED;
}

/**
 * @brief Report safe closure only after all accepted work has a durable result.
 * @return True once the underlying connection is closed permanently.
 */
bool Volume::CanExit() const noexcept {
    return GetExitState() == ExitState::CLOSED;
}

namespace Detail {

/**
 * @brief Finish accepted transactions and release the host file before announcing completion.
 * @return True on success. On failure the caller keeps the worker available for retry.
 */
bool Engine::FinishShutdown() {
    if (db_.IsOpen()) {
        db_.error_ = 0;
        Synchronize();
    } else if (!db_.error_) {
        db_.Fail(EIO);
    }
    if (db_.error_) {
        exit_error_ = db_.error_;
        if (buffered_.pending_) {
            buffered_.error_ = exit_error_;
        }
        requested_gc_.fetch_and(~closing_bit_, std::memory_order_release);
        exit_.store(ExitState::FAILED, std::memory_order_release);
        exit_.notify_all();
        return false;
    }

    /*
     * On-disk orphan and discard markers are recoverable. Do not require a
     * full collection pass during an OS shutdown deadline.
     */
    ++epoch_;
    catalog_.Invalidate();
#ifndef STRATA_NO_CACHE
    heads_.Clear();
    read_cache_.Clear();
#endif
    handles_ = {};
#ifndef STRATA_NO_CACHE
    open_index_.Rebuild(*this);
#endif
    next_descriptor_ = 3;
    ClearImages();
    if (group_) {
        buffered_.Evict();
        group_->Return(*this);
    }
    db_.Close();
    ++epoch_;
    exit_error_ = 0;
    exit_.store(ExitState::CLOSED, std::memory_order_release);
    exit_.notify_all();
    return true;
}

}
}
