/**
 * @file transfer.cc
 * @brief Forwards public transfer operations to the shared job and session.
 */

#include "transfer.h"

#include "job.h"

#include <utility>

namespace XOS::Torrent {

/**
 * @brief Attaches the public handle to a job without retaining the session.
 * @param job Transfer state.
 */
Transfer::Transfer(std::shared_ptr<Detail::Job>&& job) : job_(std::move(job)) {
}

/**
 * @brief Reads the latest available progress.
 * @return Snapshot shared by all copies of this handle.
 */
Progress Transfer::GetProgress() const {
    return job_->GetProgress();
}

/**
 * @brief Reads the saved path from the shared transfer result.
 * @return Absolute payload path, or an empty path before successful completion.
 */
std::filesystem::path Transfer::GetOutputPath() const {
    return job_->GetOutputPath();
}

/**
 * @brief Waits indefinitely for the transfer's download result.
 */
void Transfer::Wait() const {
    static_cast<void>(job_->Wait(nullptr));
}

/**
 * @brief Waits for completion up to the requested duration.
 * @param timeout Maximum time to wait.
 * @return True on success, false on timeout.
 */
bool Transfer::WaitFor(std::chrono::milliseconds timeout) const {
    return job_->Wait(&timeout);
}

/**
 * @brief Signals cancellation to the transfer workers.
 */
void Transfer::Cancel() const {
    job_->Cancel();
}

}
