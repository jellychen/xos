/**
 * @file progress.h
 * @brief Defines a snapshot of a BitTorrent transfer.
 */

#ifndef XOS_TORRENT_PROGRESS_H
#define XOS_TORRENT_PROGRESS_H

#include <cstdint>
#include <string>

namespace XOS::Torrent {

/**
 * @brief The current lifecycle stage of a transfer.
 */
enum class Phase {
    /** @brief The metadata source is waiting to be opened. */
    QUEUED,
    /** @brief A magnet transfer is retrieving its metadata. */
    FETCHING_METADATA,
    /** @brief Existing data or resume state is being checked. */
    CHECKING,
    /** @brief The payload is being downloaded or is waiting for peers. */
    DOWNLOADING,
    /** @brief The payload is complete and can be uploaded to other peers. */
    SEEDING,
    /** @brief The transfer was explicitly canceled or its client was closed. */
    CANCELED,
    /** @brief The transfer stopped because of an error. */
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
     * @brief Error details when the phase is FAILED.
     */
    std::string error_;
};

}

#endif
