/**
 * @file transfer.h
 * @brief Exposes the progress and completion of an individual BitTorrent transfer.
 */

#ifndef XOS_TORRENT_TRANSFER_H
#define XOS_TORRENT_TRANSFER_H

#include "progress.h"

#include <chrono>
#include <memory>

namespace XOS::Torrent {

class Client;

namespace Detail {
class Job;
}

/**
 * @brief A copyable handle to a queued, active, or completed transfer.
 * @details Copies observe the same result. Operations can be called from multiple threads.
 *          The client keeps the transfer running until cancellation or client destruction.
 */
class Transfer {
public:

    /**
     * @brief Reads the current transfer progress.
     * @return A snapshot of progress, rates, peers, and any failure.
     */
    [[nodiscard]] Progress GetProgress() const;

    /**
     * @brief Waits until the payload is verified and ready to seed.
     * @throws std::exception The transfer failed or was canceled before completion.
     */
    void Wait() const;

    /**
     * @brief Waits up to a duration for the same result as Wait.
     * @param timeout Maximum wait. A zero duration checks availability immediately.
     * @return True on completion or false on timeout. A timeout leaves the transfer running.
     * @throws std::exception The transfer failed or was canceled before completion.
     */
    [[nodiscard]] bool WaitFor(std::chrono::milliseconds timeout) const;

    /**
     * @brief Queues a stop for the transfer, including any seeding, and preserves the files.
     * @details A completed download remains successful. Calling Cancel again is safe.
     */
    void Cancel() const;

private:

    /**
     * @brief Attaches a handle to a client-owned transfer.
     * @param job Shared state retained by the handle.
     */
    explicit Transfer(std::shared_ptr<Detail::Job>&& job);

    /** @brief Keeps the download result available after the client is destroyed. */
    std::shared_ptr<Detail::Job> job_;

    friend class Client;
};

}

#endif
