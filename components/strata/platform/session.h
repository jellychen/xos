/**
 * @file session.h
 * @brief Shared startup and cancellation state for host mount drivers.
 */

#ifndef STRATA_PLATFORM_SESSION_H
#define STRATA_PLATFORM_SESSION_H

#if defined(__APPLE__)
#include <sys/mount.h>
#endif
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>

namespace XOS::Strata::Platform {

/**
 * @brief Observable lifetime of one mount attempt.
 */
enum class MountState : std::uint8_t {
    /**
     * @brief No active service, including after a failed attempt.
     */
    IDLE,

    /**
     * @brief Admission or driver startup is in progress.
     */
    STARTING,

    /**
     * @brief A host driver is registered and can be detached.
     */
    MOUNTED,

    /**
     * @brief Cancellation is pending or the host accepted a detach request.
     */
    STOPPING
};

/**
 * @brief One synchronized driver registration owned by a MountSession.
 */
struct Session {
    /**
     * @brief Reserve this session for a single foreground attempt.
     * @return True if no other attempt is active.
     */
    [[nodiscard]] bool Begin();

    /**
     * @brief Publish the driver handle with mutex_ held and wake cancellation waiters.
     * @param driver Non-null handle borrowed through the host loop.
     */
    void Publish(void* driver) noexcept;

    /**
     * @brief End this attempt after all driver callbacks have returned.
     */
    void Finish();

    /**
     * @brief Observe the state without borrowing the host handle.
     * @return Current state at the time the registration mutex was acquired.
     */
    [[nodiscard]] MountState State() const;

    /**
     * @brief Cancel startup or detach a running service, serializing simultaneous requests.
     * @param target Fixed host path or drive letter.
     * @param detach Driver operation invoked only with a valid registration and mutex_ held.
     * @return Zero on accepted cancellation, otherwise minus one with errno set.
     */
    [[nodiscard]] int Stop(const std::string& target, int (*detach)(Session&, const std::string&));

    /**
     * @brief Protect registration, attempt transitions and driver lifetime.
     */
    mutable std::mutex mutex_;

    /**
     * @brief Canonical host target used for ownership checks.
     */
    std::string target_;

    /**
     * @brief Borrowed driver handle, null outside the active host loop.
     */
    void* driver_ = nullptr;

    /**
     * @brief Suppress a second Finder volume for a caller-managed desktop folder.
     */
    bool hidden_ = false;

#if defined(__APPLE__)
    /** @brief Kernel identity captured when this exact native mount was published. */
    fsid_t mount_id_{};
    /** @brief Refuse forced ejection if the kernel identity was unavailable. */
    bool identified_ = false;
#endif

private:

    /**
     * @brief Notify a waiting cancellation after startup succeeds or terminates.
     */
    std::condition_variable changed_;

    /**
     * @brief Keep a delayed request from crossing into a subsequent attempt.
     */
    std::uint64_t generation_ = 0;

    /**
     * @brief Active interval, requested cancellation and accepted detach, under mutex_.
     */
    bool running_ = false, cancelled_ = false, detached_ = false;
};

}

#endif
