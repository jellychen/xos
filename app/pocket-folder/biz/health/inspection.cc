/**
 * @file inspection.cc
 * @brief Checks a detached storage file without implicitly modifying or reopening it.
 */

#include "inspection.h"
#include "../storage/disk.h"

namespace XOS::PocketFolder {

/**
 * @brief Cancel and join before any callback context is destroyed.
 */
Inspection::~Inspection() {
    if (active_) {
        Cancel();
        (void)job_.Wait();
    }
}

/**
 * @brief Admit only an idle, fully connected volume using the confirmed destination.
 * @param target Desktop folder from the confirmation.
 * @return Detach request status.
 */
Status Inspection::CheckConnected(const std::string& target) {
    auto* connection = disk_.Connection();
    if (!disk_.Online() || !disk_.SameFile() || !connection || connection->Target() != target) {
        return Status::CONFLICT;
    }
    if (Active() || !disk_.MountCount() || disk_.directory_.Loading() ||
        disk_.comparison_.Active() || disk_.Progress() == Maintenance::RUNNING) {
        return Status::BUSY;
    }
    const auto result = connection->Stop();
    waiting_          = result == Status::SUCCESS;
    return result;
}

/**
 * @brief Wait for driver success before giving the checker exclusive access.
 * @param result Driver result for the same disk.
 * @return Driver or worker admission status.
 */
Status Inspection::Detached(Status result) {
    if (!waiting_ || disk_.Connection()) {
        return Status::BUSY;
    }
    waiting_ = false;
    if (result != Status::SUCCESS) {
        return result;
    }
    const auto started = Start(Strata::Dev::DoctorMode::CHECK);
    reconnect_         = !disk_.Online();
    return started;
}

/**
 * @brief Acquire an offline file after an explicit user confirmation.
 * @param mode Read-only inspection or separately confirmed repair.
 * @return Admission or shutdown error.
 */
Status Inspection::Start(Strata::Dev::DoctorMode mode) {
    if (disk_.Busy()) {
        return Status::BUSY;
    }
    if (!disk_.SameFile()) {
        return Status::CONFLICT;
    }
    const bool wasOnline = disk_.Online();
    const auto closed    = disk_.Close();
    if (closed != Status::SUCCESS) {
        return closed;
    }
    if (wasOnline) {
        reconnect_ = false;
    }
    {
        std::lock_guard lock(mutex_);
        report_ = {};
    }
    const auto status = job_.StartVolume(disk_.Path(), Update, this, mode);
    if (status != Status::SUCCESS) {
        std::lock_guard lock(mutex_);
        // The disk is already closed. Keep a retry and a reopen path available.
        report_.status_ = status;
        finished_       = true;
        repairing_      = false;
    }
    active_ = status == Status::SUCCESS;
    if (active_) {
        finished_  = false;
        repairing_ = mode == Strata::Dev::DoctorMode::RECOVER;
    }
    return status;
}

/**
 * @brief Obtain a consistent copy for one frame.
 * @return Most recent cumulative report.
 */
Strata::Dev::DoctorReport Inspection::Report() const {
    std::lock_guard lock(mutex_);
    return report_;
}

/**
 * @brief Ask the worker to stop between verified units of work.
 */
void Inspection::Cancel() {
    if (active_ && !stopping_) {
        stopping_ = true;
        job_.Cancel();
    }
}

/**
 * @brief Collect a completed job without waiting on a running check.
 * @return True exactly once for each completed job.
 */
bool Inspection::Poll() {
    if (!active_ || job_.IsRunning()) {
        return false;
    }
    Strata::Dev::DoctorReport finalReport;
    finalReport.status_ = job_.Wait(&finalReport);
    std::lock_guard lock(mutex_);
    report_   = std::move(finalReport);
    active_   = false;
    finished_ = true;
    stopping_ = false;
    return true;
}

/**
 * @brief Receive serialized updates from the worker.
 * @param report Borrowed progress report.
 * @param context Owning controller.
 * @return True to continue.
 */
bool Inspection::Update(const Strata::Dev::DoctorReport& report, void* context) {
    auto&           self = *static_cast<Inspection*>(context);
    std::lock_guard lock(self.mutex_);
    self.report_ = report;
    return true;
}

}  // namespace XOS::PocketFolder
