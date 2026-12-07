/**
 * @file swarm.h
 * @brief Coordinates piece claims and storage among peers in one transfer.
 */

#ifndef XOS_TORRENT_SWARM_H
#define XOS_TORRENT_SWARM_H

#include "job.h"
#include "storage.h"

#include <span>

namespace XOS::Torrent::Detail {

/**
 * @brief Owns a torrent layout, piece schedule, and mapped file storage.
 */
class Swarm {
public:

    /**
     * @brief Takes ownership of the validated layout for the destination directory.
     */
    Swarm(Metainfo&& meta, const std::filesystem::path& destination);

    /**
     * @brief Checks existing blocks before scheduling downloads for missing pieces.
     */
    void Check(Job& job);

    /**
     * @brief Claims offered pieces with one pass and one lock acquisition.
     * @param bits Remote bitfield.
     * @param cursor Search position, updated to the next candidate.
     * @param claimed Destination for the claimed indices.
     * @return Number of indices written.
     */
    [[nodiscard]] std::size_t
    Claim(std::string_view bits, std::size_t& cursor, std::span<std::uint32_t> claimed);

    /**
     * @brief Returns an unfinished claim to the pool.
     */
    void Release(std::uint32_t index);

    /**
     * @brief Writes a verified piece and publishes its completion.
     */
    void Save(Job& job, std::uint32_t index, std::span<const char> bytes);

    /**
     * @brief Returns true after every piece has been verified and written.
     */
    [[nodiscard]] bool IsComplete() const noexcept;

    /**
     * @brief Returns the flag used to interrupt losing peer connections on completion.
     */
    [[nodiscard]] const std::atomic_bool& DoneFlag() const noexcept;

    /**
     * @brief Immutable metadata for this transfer.
     */
    const Metainfo meta_;
    /**
     * @brief File I/O for this payload.
     */
    Storage storage_;

private:

    /**
     * @brief Protects piece claims across peer connections.
     */
    std::mutex mutex_;
    /**
     * @brief One state per piece. Zero is missing, one claimed, two verified.
     */
    std::vector<std::uint8_t> pieces_;
    /**
     * @brief Number of pieces still missing or in flight.
     */
    std::size_t remaining_;
    /**
     * @brief Interrupts pending peer reads after the last piece is published.
     */
    std::atomic_bool done_ = false;
};

}

#endif
