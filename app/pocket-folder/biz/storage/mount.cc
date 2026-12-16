/**
 * @file mount.cc
 * @brief Runs the native mount service outside the desktop event loop.
 */

#include "mount.h"
#include "../settings/files.h"
#include "../../platform/desktop.h"

namespace XOS::PocketFolder {

/**
 * @brief Release only the original, still empty directory after unmount.
 * @param target Native path reserved by this process.
 * @param identity Identity of the folder before mounting.
 */
void Mount::ReleaseDirectory(const std::filesystem::path& target, const std::string& identity) {
    std::error_code error;
    if (!identity.empty() &&
        std::filesystem::is_directory(std::filesystem::symlink_status(target, error)) && !error &&
        Platform::DiskIdentity(target) == identity && std::filesystem::is_empty(target, error) &&
        !error) {
        std::filesystem::remove(target, error);
    }
}

/**
 * @brief Stop and join before destroying the native session.
 */
Mount::~Mount() {
    if (stopping_.valid()) {
        (void)stopping_.get();
    }
    if (service_.joinable()) {
        (void)Detach(false);
        (void)Finish();
    }
}

/**
 * @brief Reuse the desktop engine when an external application opened the workspace first.
 * @param volume Storage file owner.
 * @param name Workspace selected in the application.
 * @param workspace New handle owned by the caller.
 * @param mounted Whether the volume is published to external clients.
 * @return Storage status.
 */
Status OpenSession(Volume& volume, const std::string& name, Workspace& workspace, bool mounted) {
    const auto result = volume.OpenWorkspace(name, workspace);
    if (mounted && result == Status::BUSY) {
        return volume.ShareWorkspace(name, workspace);
    }
    return result;
}

/**
 * @brief Check close errors while preserving the live engine owned by the OS view.
 * @param workspace Handle to be destroyed immediately after this call.
 * @param mounted Whether a desktop client can share the engine.
 * @return Storage status.
 */
Status CloseSession(Workspace& workspace, bool mounted) {
    const auto result = workspace.Shutdown();
    // A shared engine rejects shutdown. Its other owners must remain usable.
    return mounted && result == Status::BUSY ? workspace.Flush() : result;
}

/**
 * @brief Bind the entire volume to its desktop folder.
 * @param volume Owner that outlives this mount.
 * @param target Absolute host folder.
 * @param identity Identity of the ordinary folder reserved by the application.
 * @return Startup admission status, final driver errors are returned by Finish.
 */
Status Mount::Start(Volume& volume, const std::string& target, const std::string& identity) {
    if (session_ || target.empty()) {
        return Status::INVALID_ARGUMENT;
    }
    target_         = target;
    directory_id_   = identity;
    using Session   = Strata::Platform::MountSession;
    auto visibility = Session::Visibility::DEFAULT;
#ifdef __APPLE__
    if (!identity.empty()) {
        folder_     = std::make_unique<Platform::DesktopFolder>();
        auto result = folder_->Prepare(HostPath(target), identity);
        if (result != Status::SUCCESS) {
            return result;
        }
        std::vector<std::string> names;
        result = volume.ListWorkspaces(names);
        if (result != Status::SUCCESS) {
            return result;
        }
        result = folder_->Update(names);
        if (result != Status::SUCCESS) {
            return result;
        }
        visibility = Session::Visibility::PRIVATE_FOLDER;
    }
#endif
    session_ = std::make_unique<Session>(volume, DriverTarget(), visibility);
    try {
        service_ = std::thread([this] {
            result_ = session_->Mount();
            done_.store(true, std::memory_order_release);
        });
    } catch (const std::system_error&) {
        return Status::IO_ERROR;
    }
    return Status::SUCCESS;
}

/**
 * @brief Keep the read-only desktop entries in sync with the workspace catalog.
 * @param names Current workspace names.
 * @return Publication status or success for a direct mount.
 */
Status Mount::UpdateFolder(std::vector<std::string>& names) {
#ifdef __APPLE__
    if (folder_) {
        return folder_->Update(names);
    }
#else
    (void)names;
#endif
    return Status::SUCCESS;
}

/**
 * @brief Start or complete an import without blocking the event loop on file reads.
 * @param volume Source of the workspace catalog.
 * @param status Receives an import error.
 * @return True after publication or a failed attempt.
 */
bool Mount::PollFolder(Volume& volume, Status& status) {
#ifdef __APPLE__
    if (folder_ && (Importing() || State() == Strata::Platform::MountState::MOUNTED)) {
        return folder_->Poll(volume, status);
    }
#else
    (void)volume;
    (void)status;
#endif
    return false;
}

/**
 * @brief Request detach and preserve a busy session so the user can retry.
 * @return Native detach result.
 */
Status Mount::Stop() {
    return stopping_.valid() || PendingImport() ? Status::BUSY : Detach(false);
}

/**
 * @brief Dispatch one native detach without blocking the window thread.
 * @param force True only after explicit consent to revoke open files.
 * @return Admission status.
 */
Status Mount::RequestStop(bool force) {
    if (stopping_.valid() || PendingImport()) {
        return Status::BUSY;
    }
    try {
        stopping_ = std::async(std::launch::async, [this, force] { return Detach(force); });
    } catch (const std::system_error&) {
        return Status::IO_ERROR;
    }
    reveal_.clear();
    return Status::SUCCESS;
}

/**
 * @brief Consume an asynchronous ejection before releasing its registration.
 * @param status Receives the first host error.
 * @return True while the worker is still active.
 */
bool Mount::PollStop(Status& status) {
    if (!stopping_.valid()) {
        return false;
    }
    if (stopping_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
        return true;
    }
    const auto result = stopping_.get();
    if (status == Status::SUCCESS) {
        status = result;
    }
    return false;
}

/**
 * @brief Wait for registration and request release while the driver stays alive.
 * @param force True to revoke open external handles.
 * @return Native release status.
 */
Status Mount::Detach(bool force) {
    if (!service_.joinable() || Done()) {
        return Status::SUCCESS;
    }
    /* Mount registers on its worker before the platform accepts cancellation. */
    while (!Done() && session_->State() == Strata::Platform::MountState::IDLE) {
        std::this_thread::yield();
    }
    const auto result = Done()  ? Status::SUCCESS
                        : force ? session_->ForceUnmount()
                                : session_->Unmount();
    return result == Status::NOT_FOUND && Done() ? Status::SUCCESS : result;
}

/**
 * @brief Join the completed service and release its desktop reservation.
 * @return First service or storage error.
 */
Status Mount::Finish() {
    if (!service_.joinable()) {
        return result_;
    }

    service_.join();
    session_.reset();
#ifdef __APPLE__
    folder_.reset();
#endif
    if (!directory_id_.empty()) {
        ReleaseDirectory(HostPath(target_), directory_id_);
        directory_id_.clear();
    }

    return result_;
}

}  // namespace XOS::PocketFolder
