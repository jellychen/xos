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
 * @brief Driver registered by a live mount, independent of compiled capabilities.
 */
enum class MountBackend : std::uint8_t {
    /**
     * @brief No published driver, including startup and failed attempts.
     */
    NONE,

    /**
     * @brief Native Apple FSKit file system extension.
     */
    FSKIT,

    /**
     * @brief Local macOS NFS version 3 fallback.
     */
    NFS_V3,

    /**
     * @brief Linux FUSE 3 service.
     */
    FUSE,

    /**
     * @brief Windows WinFsp service.
     */
    WINFSP,

    /**
     * @brief Windows Dokany service.
     */
    DOKANY
};

/**
 * @brief Startup policy. An explicit FSKit request must never run an NFS test.
 */
enum class MountPolicy : std::uint8_t {
    /**
     * @brief Choose the preferred driver with normal platform fallback.
     */
    AUTOMATIC,

    /**
     * @brief Require the native Apple extension, failing if unavailable.
     */
    FSKIT_ONLY
};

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
     * @param policy Driver constraint fixed before the foreground thread starts.
     * @return True if no other attempt is active.
     */
    [[nodiscard]] bool Begin(MountPolicy policy = MountPolicy::AUTOMATIC);

    /**
     * @brief Publish the driver handle with mutex_ held and wake cancellation waiters.
     * @param driver Non-null handle borrowed through the host loop.
     * @param backend Driver which successfully attached the target.
     */
    void Publish(void* driver, MountBackend backend) noexcept;

    /**
     * @brief Sample the published driver under the registration lock.
     * @return NONE before registration and after the driver exits.
     */
    [[nodiscard]] MountBackend Backend() const;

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

    /**
     * @brief Immutable for the duration of the current attempt.
     */
    MountPolicy policy_ = MountPolicy::AUTOMATIC;

#if defined(__APPLE__)
    /** @brief Kernel identity captured when this exact native mount was published. */
    fsid_t mount_id_{};
    /** @brief Refuse forced ejection if the kernel identity was unavailable. */
    bool identified_ = false;
#endif

private:

    /**
     * @brief Driver selected by Publish, meaningful only with a live handle.
     */
    MountBackend backend_ = MountBackend::NONE;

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
