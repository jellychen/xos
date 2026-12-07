/**
 * @file job.cc
 * @brief Implements result publication independently of the protocol and transport.
 */

#include "job.h"

#include <algorithm>
#include <limits>
#include <system_error>
#include <utility>

namespace XOS::Torrent::Detail {

/**
 * @brief Copies the current progress snapshot for any handle reader.
 */
Progress Job::GetProgress() const {
    const std::lock_guard lock(mutex_);
    auto                  progress = progress_;
    if (error_) {
        try {
            std::rethrow_exception(error_);
        } catch (const std::system_error& failure) {
            progress.error_code_ = failure.code();
            progress.error_      = failure.what();
        } catch (const std::exception& failure) {
            progress.error_ = failure.what();
        } catch (...) {
            progress.error_ = "Unknown torrent error";
        }
    }
    return progress;
}

/**
 * @brief Copies the completed location without waiting on transfer completion.
 * @return An absolute payload path or an empty path.
 */
std::filesystem::path Job::GetOutputPath() const {
    const std::lock_guard lock(mutex_);
    return progress_.output_path_;
}

/**
 * @brief Blocks until a result is available or the requested duration elapses.
 */
bool Job::Wait(const std::chrono::milliseconds* timeout) const {
    std::unique_lock lock(mutex_);
    const auto       ready = [this] { return progress_.IsDone(); };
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
    if (!progress_.output_path_.empty()) {
        return true;
    }
    throw std::system_error(std::make_error_code(std::errc::operation_canceled), "Torrent stopped");
}

/**
 * @brief Stops a queued job immediately, or signals already running workers to stop.
 */
void Job::Cancel() {
    std::shared_ptr<Swarm> seed;
    {
        const std::lock_guard lock(mutex_);
        stopping_.store(true, std::memory_order_relaxed);
        if (!started_) {
            progress_.phase_      = Phase::CANCELED;
            progress_.error_code_ = std::make_error_code(std::errc::operation_canceled);
        } else if (!progress_.output_path_.empty()) {
            progress_.phase_ = Phase::CANCELED;
            seed             = std::move(swarm_);
        }
    }
    ready_.notify_all();
}

/**
 * @brief Starts this job only if cancellation did not win the queue race.
 * @return True when the worker can proceed.
 */
bool Job::Start() {
    const std::lock_guard lock(mutex_);
    if (stopping_.load(std::memory_order_relaxed)) {
        return false;
    }
    started_         = true;
    progress_.phase_ = Phase::FETCHING_METADATA;
    return true;
}

/**
 * @brief Reports a canceled phase without copying the progress snapshot.
 * @return True once the job has stopped.
 */
bool Job::IsCanceled() const {
    const std::lock_guard lock(mutex_);
    return progress_.phase_ == Phase::CANCELED;
}

/**
 * @brief Returns the shared cancellation flag for network loops.
 */
const std::atomic_bool& Job::StopFlag() const noexcept {
    return stopping_;
}

/**
 * @brief Publishes a new phase unless the transfer has already terminated.
 */
void Job::SetPhase(Phase phase, std::int64_t total) {
    const std::lock_guard lock(mutex_);
    if (progress_.phase_ != Phase::FAILED && progress_.phase_ != Phase::CANCELED) {
        progress_.phase_       = phase;
        progress_.total_bytes_ = total;
        progress_.retries_     = 0;
        progress_.retry_reason_.clear();
    }
}

/**
 * @brief Updates the completed byte counter after verification and storage.
 */
void Job::AddVerified(std::int64_t bytes) {
    const std::lock_guard lock(mutex_);
    progress_.completed_bytes_ += bytes;
    progress_.retries_ = 0;
    progress_.retry_reason_.clear();
}

/**
 * @brief Updates the number of connected outgoing peers.
 */
void Job::AddPeer(int change) {
    const std::lock_guard lock(mutex_);
    progress_.peers_ += change;
}

/**
 * @brief Stores a bounded diagnostic without putting the transfer into a failed state.
 * @param reason Socket, tracker, or peer error reported by one attempt.
 */
void Job::ReportPeerFailure(std::string_view reason) {
    const std::lock_guard lock(mutex_);
    if (!stopping_.load(std::memory_order_relaxed) && !progress_.IsDone()) {
        progress_.retry_reason_.assign(reason.substr(0, 256));
    }
}

/**
 * @brief Increases the retry delay until verified progress resets the counter.
 * @param fallback Status used when discovery found no usable endpoint.
 * @return Delay between attempts.
 */
std::chrono::milliseconds Job::RecordRetry(std::string_view fallback) {
    const std::lock_guard lock(mutex_);
    if (progress_.retry_reason_.empty()) {
        progress_.retry_reason_.assign(fallback);
    }
    if (progress_.retries_ < std::numeric_limits<unsigned>::max()) {
        ++progress_.retries_;
    }
    return std::chrono::milliseconds(250u << std::min(progress_.retries_ - 1, 6u));
}

/**
 * @brief Atomically publishes a completed and flushed payload.
 * @param swarm Storage to retain for inbound connections.
 * @param output Absolute payload path to retain after seeding.
 */
void Job::Complete(const std::shared_ptr<Swarm>& swarm, std::filesystem::path&& output) {
    {
        const std::lock_guard lock(mutex_);
        progress_.retry_reason_.clear();
        progress_.retries_ = 0;
        if (stopping_.load(std::memory_order_relaxed)) {
            progress_.phase_      = Phase::CANCELED;
            progress_.error_code_ = std::make_error_code(std::errc::operation_canceled);
        } else {
            progress_.phase_       = Phase::SEEDING;
            progress_.output_path_ = std::move(output);
            swarm_                 = swarm;
        }
    }
    ready_.notify_all();
}

/**
 * @brief Makes a canceled or failed result visible after worker cleanup.
 */
void Job::Close(std::exception_ptr error) {
    {
        const std::lock_guard lock(mutex_);
        if (progress_.IsDone()) {
            return;
        }
        error_           = std::move(error);
        progress_.phase_ = error_ ? Phase::FAILED : Phase::CANCELED;
        if (!error_) {
            progress_.error_code_ = std::make_error_code(std::errc::operation_canceled);
        }
        progress_.retry_reason_.clear();
        stopping_.store(true, std::memory_order_relaxed);
    }
    ready_.notify_all();
}

/**
 * @brief Returns a strong storage reference for one inbound connection.
 */
std::shared_ptr<Swarm> Job::Seed() const {
    const std::lock_guard lock(mutex_);
    return swarm_;
}

}
