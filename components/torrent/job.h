/**
 * @file job.h
 * @brief Publishes asynchronous progress and completion to transfer handles.
 */

#ifndef XOS_TORRENT_JOB_H
#define XOS_TORRENT_JOB_H

#include "progress.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <exception>
#include <memory>
#include <mutex>

namespace XOS::Torrent::Detail {

class Swarm;

/** @brief Transfer state shared by worker threads and user handles. */
class Job {
public:

    /** @brief Reads a progress snapshot without contacting a peer or the filesystem. */
    [[nodiscard]] Progress GetProgress() const;

    /** @brief Waits for verification, cancellation, or failure. Null means unlimited wait. */
    [[nodiscard]] bool Wait(const std::chrono::milliseconds* timeout) const;

    /** @brief Requests cancellation and releases seeding state owned by the transfer. */
    void Cancel();

    /** @brief Returns the stop flag observed by socket and storage workers. */
    [[nodiscard]] const std::atomic_bool& StopFlag() const noexcept;

    /** @brief Updates the visible phase and known payload size. */
    void SetPhase(Phase phase, std::int64_t total = 0);

    /** @brief Adds verified payload bytes to progress. */
    void AddVerified(std::int64_t bytes);

    /** @brief Reports a newly opened or closed outgoing peer connection. */
    void AddPeer(int change);

    /** @brief Publishes successful completion and exposes the payload to inbound peers. */
    void Complete(const std::shared_ptr<Swarm>& swarm);

    /** @brief Reports a failure, or cancellation when no failure is supplied. */
    void Close(std::exception_ptr error = {});

    /** @brief Returns the swarm only while this transfer is seeding. */
    [[nodiscard]] std::shared_ptr<Swarm> Seed() const;

private:

    /** @brief Serializes progress and result updates. */
    mutable std::mutex mutex_;
    /** @brief Wakes every reader when a terminal download result is published. */
    mutable std::condition_variable ready_;
    /** @brief Progress counters and lifecycle state. */
    Progress progress_;
    /** @brief First terminal failure. */
    std::exception_ptr error_;
    /** @brief Successful result, retained after the client or seed stops. */
    bool complete_ = false;
    /** @brief Interrupt signal for active operations. */
    std::atomic_bool stopping_ = false;
    /** @brief Verified payload served by inbound sockets. */
    std::shared_ptr<Swarm> swarm_;
};

}

#endif
