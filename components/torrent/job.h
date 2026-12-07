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
#include <filesystem>
#include <memory>
#include <mutex>
#include <string_view>

namespace XOS::Torrent::Detail {

class Swarm;

/**
 * @brief Transfer state shared by worker threads and user handles.
 */
class Job {
public:

    /**
     * @brief Reads a progress snapshot without contacting a peer or the filesystem.
     */
    [[nodiscard]] Progress GetProgress() const;

    /**
     * @brief Reads the result path without copying the other progress fields.
     * @return The successful output path, or an empty path.
     */
    [[nodiscard]] std::filesystem::path GetOutputPath() const;

    /**
     * @brief Waits for verification, cancellation, or failure. Null means unlimited wait.
     */
    [[nodiscard]] bool Wait(const std::chrono::milliseconds* timeout) const;

    /**
     * @brief Requests cancellation and releases seeding state owned by the transfer.
     */
    void Cancel();

    /**
     * @brief Claims a queued transfer before its worker starts touching disk or the network.
     * @return True when it was started, false when it was already canceled.
     */
    [[nodiscard]] bool Start();

    /**
     * @brief Checks for a terminal cancellation before reusing a registered swarm identity.
     * @return True when the transfer has stopped.
     */
    [[nodiscard]] bool IsCanceled() const;

    /**
     * @brief Returns the stop flag observed by socket and storage workers.
     */
    [[nodiscard]] const std::atomic_bool& StopFlag() const noexcept;

    /**
     * @brief Updates the visible phase and known payload size.
     */
    void SetPhase(Phase phase, std::int64_t total = 0);

    /**
     * @brief Adds verified payload bytes to progress.
     */
    void AddVerified(std::int64_t bytes);

    /**
     * @brief Reports a newly opened or closed outgoing peer connection.
     */
    void AddPeer(int change);

    /**
     * @brief Records a temporary discovery or peer failure.
     * @param reason Diagnostic from the most recent network operation.
     */
    void ReportPeerFailure(std::string_view reason);

    /**
     * @brief Counts a retry and picks a bounded backoff.
     * @param fallback Status to show when none of the peers returned a diagnostic.
     * @return Delay before retrying a failed network round.
     */
    [[nodiscard]] std::chrono::milliseconds RecordRetry(std::string_view fallback);

    /**
     * @brief Publishes successful completion and exposes the payload to inbound peers.
     * @param swarm Verified storage kept alive for seeding.
     * @param output Absolute path to the completed file or directory.
     */
    void Complete(const std::shared_ptr<Swarm>& swarm, std::filesystem::path&& output);

    /**
     * @brief Reports a failure, or cancellation when no failure is supplied.
     */
    void Close(std::exception_ptr error = {});

    /**
     * @brief Returns the swarm only while this transfer is seeding.
     */
    [[nodiscard]] std::shared_ptr<Swarm> Seed() const;

private:

    /**
     * @brief Serializes progress and result updates.
     */
    mutable std::mutex mutex_;
    /**
     * @brief Wakes every reader when a terminal download result is published.
     */
    mutable std::condition_variable ready_;
    /**
     * @brief Progress counters and lifecycle state.
     */
    Progress progress_;
    /**
     * @brief First terminal failure.
     */
    std::exception_ptr error_;
    /**
     * @brief Whether a worker has claimed this transfer from the queue.
     */
    bool started_ = false;
    /**
     * @brief Interrupt signal for active operations.
     */
    std::atomic_bool stopping_ = false;
    /**
     * @brief Verified payload served by inbound sockets.
     */
    std::shared_ptr<Swarm> swarm_;
};

}

#endif
