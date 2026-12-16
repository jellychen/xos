/**
 * @file session.cc
 * @brief Serialize host registration and cancellation independently of volume I/O.
 */

#include "session.h"

#include <cerrno>
#include <cstdlib>

namespace XOS::Strata::Platform {

/**
 * @brief Return the backend only while its handle is registered.
 * @return Published backend or NONE during discovery and after teardown.
 */
MountBackend Session::Backend() const {
    std::lock_guard lock(mutex_);
    return driver_ ? backend_ : MountBackend::NONE;
}

/**
 * @brief Reserve one generation before the driver starts.
 * @param policy Driver constraint for this attempt.
 * @return False if another foreground thread owns this session.
 */
bool Session::Begin(MountPolicy policy) {
    std::lock_guard lock(mutex_);
    if (running_) {
        return false;
    }
    policy_ = policy;
    ++generation_;
    running_   = true;
    cancelled_ = detached_ = false;
    return true;
}

/**
 * @brief Publish the handle inside the driver's existing registration critical section.
 * @param driver Handle valid until cleared under the same mutex.
 * @param backend Actual driver for this registration.
 */
void Session::Publish(void* driver, MountBackend backend) noexcept {
    backend_ = backend;
#if defined(__APPLE__)
    /*
     * Only consult the cached mount table. A statfs request to our own NFS
     * server could wait for the very thread publishing this registration.
     */
    identified_           = false;
    struct statfs* mounts = nullptr;
    const int      count  = getmntinfo_r_np(&mounts, MNT_NOWAIT);
    for (int i = 0; i < count; ++i) {
        if (target_ == mounts[i].f_mntonname) {
            mount_id_   = mounts[i].f_fsid;
            identified_ = true;
            break;
        }
    }
    std::free(mounts);
#endif
    driver_ = driver;
    changed_.notify_all();
}

/**
 * @brief Release startup waiters on both failed startup and completed service.
 */
void Session::Finish() {
    std::lock_guard lock(mutex_);
    driver_ = nullptr;
    target_.clear();
    backend_ = MountBackend::NONE;
    running_ = false;
    changed_.notify_all();
}

/**
 * @brief Report the current service state without transferring driver ownership.
 * @return IDLE after the foreground attempt has finished.
 */
MountState Session::State() const {
    std::lock_guard lock(mutex_);
    if (!running_) {
        return MountState::IDLE;
    }
    if (cancelled_ || detached_) {
        return MountState::STOPPING;
    }
    return driver_ ? MountState::MOUNTED : MountState::STARTING;
}

/**
 * @brief Wait out driver startup without holding any engine lock.
 * @param target Host name bound to the session.
 * @param detach Native detach function called synchronously with mutex_ held.
 * @return Zero after cancellation or accepted detach, minus one with errno on failure.
 */
int Session::Stop(const std::string& target, int (*detach)(Session&, const std::string&)) {
    std::unique_lock lock(mutex_);
    if (!running_) {
        errno = ENOENT;
        return -1;
    }

    /*
     * An early cancellation can skip startup. If the host is already in its
     * mount call, wait for a valid handle or for that exact attempt to end.
     */
    const auto generation = generation_;
    cancelled_            = true;
    changed_.wait(
        lock, [&] { return generation_ != generation || !running_ || driver_ || detached_; });
    if (generation_ != generation || !running_ || detached_) {
        return 0;
    }

    /*
     * Do not invalidate the live handle on EBUSY. The user can close open
     * documents and retry against the same registered mount.
     */
    if (detach(*this, target) < 0) {
        cancelled_ = false;
        return -1;
    }
    detached_ = true;
    return 0;
}

}
