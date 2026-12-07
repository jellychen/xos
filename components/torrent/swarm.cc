/**
 * @file swarm.cc
 * @brief Checks on-disk data and coordinates concurrent verified piece storage.
 */

#include "swarm.h"

#include <algorithm>
#include <utility>

namespace XOS::Torrent::Detail {

/**
 * @brief Prepares one state entry per piece.
 */
Swarm::Swarm(Metainfo&& meta, const std::filesystem::path& destination)
    : meta_(std::move(meta)),
      storage_(meta_, destination),
      pieces_(meta_.PieceCount()),
      remaining_(pieces_.size()) {
}

/**
 * @brief Reuses existing local pieces only after checking their hashes.
 */
void Swarm::Check(Job& job) {
    job.SetPhase(Phase::CHECKING, meta_.payload_size_);
    std::string bytes;
    for (std::size_t index = 0; index < pieces_.size() && !job.StopFlag().load(); ++index) {
        const auto offset = static_cast<std::int64_t>(index) * meta_.piece_length_;
        bytes.resize(meta_.PieceSize(index));
        if (storage_.Read(offset, bytes) && meta_.Verify(index, bytes)) {
            pieces_[index] = 2;
            --remaining_;
            job.AddVerified(storage_.PayloadBytes(offset, bytes.size()));
        }
    }
    done_.store(remaining_ == 0, std::memory_order_relaxed);
}

/**
 * @brief Claims as many eligible pieces as possible in one traversal of the schedule.
 * @param bits Bitfield supplied by the connected peer.
 * @param cursor Starting position, advanced after each candidate.
 * @param claimed Output buffer limiting the number of pieces to claim.
 * @return Number of reserved pieces written into claimed.
 */
std::size_t
Swarm::Claim(std::string_view bits, std::size_t& cursor, std::span<std::uint32_t> claimed) {
    const std::lock_guard lock(mutex_);
    std::size_t           count = 0;
    for (std::size_t attempt = 0; attempt < pieces_.size() && count < claimed.size(); ++attempt) {
        const auto index = cursor;
        if (++cursor == pieces_.size()) {
            cursor = 0;
        }
        if (pieces_[index] == 0 && index / 8 < bits.size() &&
            (static_cast<unsigned char>(bits[index / 8]) & (0x80 >> (index % 8))) != 0) {
            pieces_[index]   = 1;
            claimed[count++] = static_cast<std::uint32_t>(index);
        }
    }
    return count;
}

/**
 * @brief Makes one failed or interrupted piece available to another peer.
 */
void Swarm::Release(std::uint32_t index) {
    const std::lock_guard lock(mutex_);
    if (pieces_[index] == 1) {
        pieces_[index] = 0;
    }
}

/**
 * @brief Stores verified bytes before removing the piece from the missing count.
 */
void Swarm::Save(Job& job, std::uint32_t index, std::span<const char> bytes) {
    const auto offset = static_cast<std::int64_t>(index) * meta_.piece_length_;
    job.AddVerified(storage_.Write(offset, bytes));
    const std::lock_guard lock(mutex_);
    pieces_[index] = 2;
    done_.store(--remaining_ == 0, std::memory_order_relaxed);
}

/**
 * @brief Reports whether any pieces still need to be stored.
 */
bool Swarm::IsComplete() const noexcept {
    return done_.load(std::memory_order_relaxed);
}

/**
 * @brief Exposes the completion flag for pending peer reads and writes.
 */
const std::atomic_bool& Swarm::DoneFlag() const noexcept {
    return done_;
}

}
