/**
 * @file mount.cc
 * @brief Own mount admission and release outside the storage engine.
 */

#include "mount.h"

#include "platform.h"
#include "mount-tree.h"
#include "../fs/dev-cxx.h"
#include "../fs/lease.h"

#include <utility>

namespace XOS::Strata::Platform {

/**
 * @brief Bind a native volume without performing host I/O.
 * @param volume Borrowed volume.
 * @param target Absolute directory or supported drive letter.
 */
MountSession::MountSession(Volume& volume, std::string target)
    : volume_(&volume), target_(std::move(target)) {
}

/**
 * @brief Bind a developer workspace without performing host I/O.
 * @param workspace Borrowed workspace.
 * @param target Absolute directory or supported drive letter.
 */
MountSession::MountSession(Dev::Workspace& workspace, std::string target)
    : MountSession(workspace.Native(), std::move(target)) {
}

/**
 * @brief Bind an entire workspace directory to one platform target.
 * @param directory Multi-workspace volume.
 * @param target Host target.
 */
MountSession::MountSession(Dev::WorkspaceVolume& directory, std::string target)
    : MountSession(directory, std::move(target), Visibility::DEFAULT) {
}

/**
 * @brief Choose how the host advertises this aggregate mount.
 * @param directory Catalog borrowed until unmount.
 * @param target Host directory.
 * @param visibility Caller-owned folders already have a visible entry.
 */
MountSession::MountSession(
    Dev::WorkspaceVolume& directory,
    std::string           target,
    Visibility            visibility)
    : directory_(&directory), target_(std::move(target)) {
    registration_.hidden_ = visibility == Visibility::PRIVATE_FOLDER;
}

/**
 * @brief Serve the host until ejection, shutdown of the driver or an error.
 * @return SUCCESS after clean detach, BUSY for an active lease, or a typed error.
 */
Dev::Status MountSession::Mount() {
    return Mount(MountPolicy::AUTOMATIC);
}

/**
 * @brief Reserve one attempt with an immutable driver policy.
 * @param policy Driver selection for this invocation.
 * @return Completion status, including UNSUPPORTED for unavailable strict requests.
 */
Dev::Status MountSession::Mount(MountPolicy policy) {
#ifndef STRATA_MACOS_MOUNT
    if (policy == MountPolicy::FSKIT_ONLY) {
        errno = ENOTSUP;
        return Dev::Status::UNSUPPORTED;
    }
#endif
    if (!registration_.Begin(policy)) {
        errno = EBUSY;
        return Dev::Status::BUSY;
    }

    const auto result = Serve();
    const int  error  = errno;
    registration_.Finish();
    errno = error;
    return result;
}

/**
 * @brief Keep startup, service and final synchronization inside one volume lease.
 * @return SUCCESS when cancelled before startup or after a clean detach.
 */
Dev::Status MountSession::Serve() {
    Detail::Lease lease;
    MountTree     tree(volume_, &changes_);
    if ((volume_ && lease.Acquire(*volume_) < 0) || (directory_ && tree.Bind(*directory_) < 0)) {
        return Dev::Detail::Failure();
    }

    const auto features = Capabilities();
    if (!features.directory_ && !features.drive_) {
        errno = ENOTSUP;
        return Dev::Status::UNSUPPORTED;
    }
    if (target_.empty() || target_.find('\0') != target_.npos) {
        errno = EINVAL;
        return Dev::Status::INVALID_ARGUMENT;
    }

    /*
     * The lease covers driver startup, callbacks and final synchronization.
     * All failure paths release it, including missing host support.
     */
    if (registration_.State() == MountState::STOPPING) {
        return Dev::Status::SUCCESS;
    }
    if (RunDriver(registration_, tree, target_) < 0) {
        return Dev::Detail::Failure();
    }
    return tree.Flush() < 0 ? Dev::Detail::Failure() : Dev::Status::SUCCESS;
}

/**
 * @brief Request ejection of this session without affecting any other mount.
 * @return SUCCESS when accepted, NOT_FOUND before registration or after detach,
 * or UNSUPPORTED when there is no host driver.
 */
Dev::Status MountSession::Unmount() {
    const auto features = Capabilities();
    if (!features.directory_ && !features.drive_) {
        errno = ENOTSUP;
        return Dev::Status::UNSUPPORTED;
    }
    return registration_.Stop(target_, StopDriver) < 0 ? Dev::Detail::Failure()
                                                       : Dev::Status::SUCCESS;
}

/**
 * @brief Revoke external handles without bypassing driver completion or final flush.
 * @return Native detach status, or UNSUPPORTED without a force-capable driver.
 */
Dev::Status MountSession::ForceUnmount() {
#ifdef STRATA_MACOS_MOUNT
    return registration_.Stop(target_, ForceStopDriver) < 0 ? Dev::Detail::Failure()
                                                            : Dev::Status::SUCCESS;
#else
    errno = ENOTSUP;
    return Dev::Status::UNSUPPORTED;
#endif
}

/**
 * @brief Query the platform session without acquiring the volume mutex.
 * @return Latest synchronized state of this attempt.
 */
MountState MountSession::State() const {
    return registration_.State();
}

}
