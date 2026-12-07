/**
 * @file job.cc
 * @brief Implements result publication independently of the protocol and transport.
 */

#include "job.h"

#include <system_error>
#include <utility>

namespace XOS::Torrent::Detail {

/** @brief Copies the current progress snapshot for any handle reader. */
Progress Job::GetProgress() const {
    const std::lock_guard lock(mutex_);
    return progress_;
}

/** @brief Blocks until a result is available or the requested duration elapses. */
bool Job::Wait(const std::chrono::milliseconds* timeout) const {
    std::unique_lock lock(mutex_);
    const auto       ready = [this] {
        return complete_ || progress_.phase_ == Phase::CANCELED ||
               progress_.phase_ == Phase::FAILED;
    };
    if (timeout != nullptr) {
        if (!ready_.wait_for(lock, *timeout, ready)) {
            return false;
        }
    } else {
        ready_.wait(lock, ready);
    }
    if (error_) {
        std::rethrow_exception(error_);
    }
    if (complete_) {
        return true;
    }
    throw std::system_error(std::make_error_code(std::errc::operation_canceled), "Torrent stopped");
}

/** @brief Stops workers and immediately detaches an already-completed seed. */
void Job::Cancel() {
    stopping_.store(true, std::memory_order_relaxed);
    const std::lock_guard lock(mutex_);
    if (complete_) {
        progress_.phase_ = Phase::CANCELED;
        swarm_.reset();
    }
}

/** @brief Returns the shared cancellation flag for network loops. */
const std::atomic_bool& Job::StopFlag() const noexcept {
    return stopping_;
}

/** @brief Publishes a new phase unless the transfer has already terminated. */
void Job::SetPhase(Phase phase, std::int64_t total) {
    const std::lock_guard lock(mutex_);
    if (progress_.phase_ != Phase::FAILED && progress_.phase_ != Phase::CANCELED) {
        progress_.phase_       = phase;
        progress_.total_bytes_ = total;
    }
}

/** @brief Updates the completed byte counter after verification and storage. */
void Job::AddVerified(std::int64_t bytes) {
    const std::lock_guard lock(mutex_);
    progress_.completed_bytes_ += bytes;
}

/** @brief Updates the number of connected outgoing peers. */
void Job::AddPeer(int change) {
    const std::lock_guard lock(mutex_);
    progress_.peers_ += change;
}

/** @brief Atomically publishes a completed and flushed payload. */
void Job::Complete(const std::shared_ptr<Swarm>& swarm) {
    {
        const std::lock_guard lock(mutex_);
        if (stopping_.load(std::memory_order_relaxed)) {
            progress_.phase_ = Phase::CANCELED;
        } else {
            complete_        = true;
            progress_.phase_ = Phase::SEEDING;
            swarm_           = swarm;
        }
    }
    ready_.notify_all();
}

/** @brief Makes a canceled or failed result visible after worker cleanup. */
void Job::Close(std::exception_ptr error) {
    {
        const std::lock_guard lock(mutex_);
        if (progress_.phase_ == Phase::FAILED || progress_.phase_ == Phase::CANCELED || complete_) {
            return;
        }
        error_           = std::move(error);
        progress_.phase_ = error_ ? Phase::FAILED : Phase::CANCELED;
        if (error_) {
            try {
                std::rethrow_exception(error_);
            } catch (const std::exception& failure) {
                progress_.error_ = failure.what();
            } catch (...) {
                progress_.error_ = "Unknown torrent error";
            }
        }
        stopping_.store(true, std::memory_order_relaxed);
    }
    ready_.notify_all();
}

/** @brief Returns a strong storage reference for one inbound connection. */
std::shared_ptr<Swarm> Job::Seed() const {
    const std::lock_guard lock(mutex_);
    return swarm_;
}

}
