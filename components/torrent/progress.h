/**
 * @file progress.h
 * @brief Defines a snapshot of a BitTorrent transfer.
 */

#ifndef XOS_TORRENT_PROGRESS_H
#define XOS_TORRENT_PROGRESS_H

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <string>
#include <system_error>

namespace XOS::Torrent {

/**
 * @brief The current lifecycle stage of a transfer.
 */
enum class Phase {
    /**
     * @brief The metadata source is waiting to be opened.
     */
    QUEUED,
    /**
     * @brief A worker is reading a local torrent file or retrieving metadata for a magnet link.
     */
    FETCHING_METADATA,
    /**
     * @brief Existing data or resume state is being checked.
     */
    CHECKING,
    /**
     * @brief The payload is being downloaded or is waiting for peers.
     */
    DOWNLOADING,
    /**
     * @brief The payload is complete and can be uploaded to other peers.
     */
    SEEDING,
    /**
     * @brief The transfer was explicitly canceled or its client was closed.
     */
    CANCELED,
    /**
     * @brief The transfer stopped because of an error.
     */
    FAILED
};

/**
 * @brief A point-in-time view of the transfer. Byte counts exclude protocol overhead.
 */
struct Progress {
    /**
     * @brief Current transfer stage.
     */
    Phase phase_ = Phase::QUEUED;

    /**
     * @brief Bytes of verified payload present on disk.
     */
    std::int64_t completed_bytes_ = 0;

    /**
     * @brief Total payload size, or zero while metadata is unavailable.
     */
    std::int64_t total_bytes_ = 0;

    /**
     * @brief Number of currently connected peers.
     */
    int peers_ = 0;

    /**
     * @brief Consecutive attempts without metadata or verified payload progress.
     */
    unsigned retries_ = 0;

    /**
     * @brief Recoverable failure or reason for waiting for peers. Cleared by new progress.
     */
    std::string retry_reason_;

    /**
     * @brief Error details when the phase is FAILED.
     */
    std::string error_;

    /**
     * @brief Error code for a failed or canceled download, when available.
     */
    std::error_code error_code_;

    /**
     * @brief Absolute path to the verified file or top-level payload directory after success.
     */
    std::filesystem::path output_path_;

    /**
     * @brief Checks whether waiting for the download result has ended.
     * @return True on success, failure, or cancellation. Seeding can continue after success.
     */
    [[nodiscard]] bool IsDone() const noexcept {
        return phase_ == Phase::SEEDING || phase_ == Phase::FAILED || phase_ == Phase::CANCELED;
    }

    /**
     * @brief Returns the verified fraction as a percentage.
     * @return A value from zero to one hundred. Zero while metadata is pending.
     */
    [[nodiscard]] double Percent() const noexcept {
        if (total_bytes_ <= 0) {
            return phase_ == Phase::SEEDING || !output_path_.empty() ? 100.0 : 0.0;
        }
        return 100.0 *
               static_cast<double>(std::clamp(completed_bytes_, std::int64_t{0}, total_bytes_)) /
               static_cast<double>(total_bytes_);
    }
};

}

#endif
