/**
 * @file dev.doctor.cc
 * @brief Serialize offline jobs, deliver progress on the worker and join on destruction.
 */

#include "dev.doctor.h"

#include "doctor-scan.h"

namespace XOS::Strata::Dev {

namespace {

/**
 * @brief Detect a callback trying to join its own thread before taking the lifecycle lock.
 */
thread_local const Doctor* current_doctor = nullptr;

/**
 * @brief Reject paths that could be truncated when converted to a native filename.
 * @param path Host path borrowed for validation.
 * @return True for a nonempty path without embedded null characters.
 */
bool Valid(const std::filesystem::path& path) {
    const auto& name = path.native();
    return !name.empty() && name.find(std::filesystem::path::value_type{}) == name.npos;
}

}

/**
 * @brief Join even after cancellation so borrowed callback state has a definite last use.
 */
Doctor::~Doctor() {
    Cancel();
    worker_.Join();
}

/**
 * @brief Start the exclusive worker while the submitting thread owns the lifecycle lock.
 * @param path Existing host volume.
 * @param callback Optional event receiver.
 * @param context Borrowed callback state.
 * @param mode Check-only or explicit recovery.
 * @param directory True for a workspace directory.
 * @return Submission status. Failed submissions deliver no events.
 */
Status Doctor::Launch(
    const std::filesystem::path& path,
    DoctorCallback               callback,
    void*                        context,
    DoctorMode                   mode,
    bool                         directory) {
    if (!Valid(path) || (mode != DoctorMode::CHECK && mode != DoctorMode::RECOVER)) {
        return Status::INVALID_ARGUMENT;
    }
    if (!SupportsBackend(MetadataBackend::LOG)) {
        return Status::UNSUPPORTED;
    }

    /*
     * A completed thread may still be joinable. Publish the full new request before
     * allowing cancellation and before handing control to the native entry point.
     */
    std::error_code failure;
    path_ = std::filesystem::absolute(path, failure);
    if (failure) {
        errno = failure.default_error_condition().value();
        return Detail::Failure();
    }
    worker_.Join();
    report_    = {};
    directory_ = directory;
    mode_      = mode;
    callback_  = callback;
    context_   = context;
    cancelled_.store(false, std::memory_order_relaxed);
    running_.store(true, std::memory_order_release);
    const int error = worker_.Start(Run, this);
    submitted_      = !error;
    if (error) {
        running_.store(false, std::memory_order_release);
        errno = error;
        return error == EAGAIN ? Status::BUSY : Detail::Failure();
    }
    return Status::SUCCESS;
}

/**
 * @brief Submit a standalone LOG scan without waiting for a previous worker.
 * @param path Existing standalone file.
 * @param callback Optional event receiver.
 * @param context Borrowed state until completion.
 * @param mode Source mutation policy.
 * @return Submission status.
 */
Status Doctor::Start(
    const std::filesystem::path& path,
    DoctorCallback               callback,
    void*                        context,
    DoctorMode                   mode) {
    std::unique_lock lock(mutex_, std::try_to_lock);
    if (!lock || IsRunning()) {
        return Status::BUSY;
    }
    file_.clear();
    return Launch(path, callback, context, mode, false);
}

/**
 * @brief Submit an offline directory scan with one physical lock for all children.
 * @param path Existing multi-workspace file.
 * @param callback Optional event receiver.
 * @param context Borrowed state until completion.
 * @param mode Source mutation policy.
 * @return Submission status.
 */
Status Doctor::StartVolume(
    const std::filesystem::path& path,
    DoctorCallback               callback,
    void*                        context,
    DoctorMode                   mode) {
    std::unique_lock lock(mutex_, std::try_to_lock);
    if (!lock || IsRunning()) {
        return Status::BUSY;
    }
    file_.clear();
    return Launch(path, callback, context, mode, true);
}

/**
 * @brief Copy job arguments before scheduling an independent historical extraction.
 * @param path Existing host file.
 * @param file Historical path.
 * @param snapshot Retained version or zero for the recovered live view.
 * @param destination New output file.
 * @param callback Optional event receiver.
 * @param context Borrowed state until completion.
 * @param workspace Optional child name.
 * @return Submission status.
 */
Status Doctor::RecoverFile(
    const std::filesystem::path& path,
    const std::string&           file,
    std::int64_t                 snapshot,
    const std::filesystem::path& destination,
    DoctorCallback               callback,
    void*                        context,
    const std::string&           workspace) {
    std::unique_lock lock(mutex_, std::try_to_lock);
    if (!lock || IsRunning()) {
        return Status::BUSY;
    }
    if (!Valid(destination) || snapshot < 0 || !file.starts_with('/') ||
        file.find('\0') != file.npos) {
        return Status::INVALID_ARGUMENT;
    }

    /*
     * Resolve relative host names before returning to the caller. A later
     * working directory change must not redirect either end of the rescue.
     */
    std::error_code failure;
    destination_ = std::filesystem::absolute(destination, failure);
    if (failure) {
        errno = failure.default_error_condition().value();
        return Detail::Failure();
    }
    file_      = file;
    snapshot_  = snapshot;
    workspace_ = workspace;
    return Launch(path, callback, context, DoctorMode::CHECK, !workspace.empty());
}

/**
 * @brief Request a stop without waiting for a callback, native read or commit.
 */
void Doctor::Cancel() noexcept {
    cancelled_.store(true, std::memory_order_release);
}

/**
 * @brief Observe whether callbacks can still occur for this job.
 * @return True while the worker is active.
 */
bool Doctor::IsRunning() const noexcept {
    return running_.load(std::memory_order_acquire);
}

/**
 * @brief Join without holding any storage lock.
 * @param report Optional copy of the final counters and error.
 * @return Worker status, or a lifecycle error if no join is possible.
 */
Status Doctor::Wait(DoctorReport* report) {
    if (current_doctor == this) {
        return Status::BUSY;
    }
    std::lock_guard lock(mutex_);
    if (!submitted_) {
        return Status::NOT_OPEN;
    }
    worker_.Join();
    if (report) {
        *report = report_;
    }
    if (report_.error_) {
        errno = report_.error_;
    }
    return report_.status_;
}

/**
 * @brief Invoke application code only on the private worker.
 * @param event Current event.
 * @return False once a stop has been requested.
 */
bool Doctor::Notify(DoctorEvent event) {
    report_.event_ = event;
    if (callback_ && !callback_(report_, context_) && event != DoctorEvent::FINISHED) {
        Cancel();
    }
    return !cancelled_.load(std::memory_order_acquire);
}

/**
 * @brief Complete every accepted job exactly once, including cancellation during STARTED.
 * @param context Doctor retained by its joining owner.
 */
void Doctor::Run(void* context) {
    auto& owner    = *static_cast<Doctor*>(context);
    current_doctor = &owner;
    auto& report   = owner.report_;
    int   error    = ECANCELED;
    if (owner.Notify(DoctorEvent::STARTED)) {
        XOS::Strata::Detail::DoctorScan scan(owner);
        error = scan.Execute();
    }
    report.error_ = error;
    if (error) {
        errno          = error;
        report.status_ = Detail::Failure();
    } else if (owner.file_.empty() && report.damaged_roots_ > report.repaired_roots_) {
        report.status_ = Status::NEEDS_REPAIR;
    }
    owner.Notify(DoctorEvent::FINISHED);
    current_doctor = nullptr;
    owner.running_.store(false, std::memory_order_release);
}

}
