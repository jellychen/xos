/**
 * @file piece-batch.cc
 * @brief Collects multiple pieces per request window and publishes only verified data.
 */

#include "piece-batch.h"

#include "wire.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <stdexcept>

namespace XOS::Torrent::Detail {

/**
 * @brief Binds a peer's reusable request and payload storage to its swarm.
 * @param swarm Source of piece claims and file layout.
 */
PieceBatch::PieceBatch(Swarm& swarm) noexcept : swarm_(swarm) {
}

/**
 * @brief Releases any piece interrupted before its verification and write finished.
 */
PieceBatch::~PieceBatch() {
    Release();
}

/**
 * @brief Sizes the batch from the peer's request window and the torrent's piece length.
 * @param available Remote bitfield.
 * @param cursor Current search position in the piece list.
 * @param limit Maximum outstanding requests allowed on the connection.
 * @return All block requests for this batch.
 */
std::span<const BlockRequest>
PieceBatch::Begin(std::string_view available, std::size_t& cursor, std::size_t limit) {
    Release();
    requests_.clear();
    const auto blocksPerPiece = (swarm_.meta_.piece_length_ + kBlockLength - 1) / kBlockLength;
    const auto pieceLimit     = std::max(std::size_t{1}, 2 * limit / blocksPerPiece);

    // Reserve before claiming so allocation failure cannot leave untracked claims.
    pieces_.reserve(pieceLimit);
    std::array<std::uint32_t, kMaxQueuedBlocks> indices;
    const auto claimed = swarm_.Claim(available, cursor, std::span(indices).first(pieceLimit));
    std::sort(indices.begin(), indices.begin() + claimed);
    for (std::size_t position = 0; position < claimed; ++position) {
        pieces_.push_back({indices[position], 0, 0});
    }

    std::size_t size = 0;
    for (auto& piece : pieces_) {
        piece.payload_offset_ = size;
        piece.first_request_  = requests_.size();
        const auto pieceSize  = static_cast<std::uint32_t>(swarm_.meta_.PieceSize(piece.index_));
        for (std::uint32_t offset = 0; offset < pieceSize; offset += kBlockLength) {
            requests_.push_back({piece.index_, offset, std::min(kBlockLength, pieceSize - offset)});
        }
        piece.remaining_ = requests_.size() - piece.first_request_;
        size += pieceSize;
    }
    data_.resize(size);
    received_.assign(requests_.size(), 0);
    sent_     = 0;
    answered_ = 0;
    return requests_;
}

/**
 * @brief Extends the range of requests queued on the socket.
 * @param count Number of newly sent requests.
 */
void PieceBatch::Sent(std::size_t count) noexcept {
    sent_ += count;
}

/**
 * @brief Accepts exact matching responses and persists each completed piece independently.
 * @param frame Complete piece response from the peer.
 * @param job Transfer receiving verified bytes or storage errors.
 * @return True on the first valid response to a pending request.
 * @throws std::exception The response completed a corrupt piece or storage failed.
 */
bool PieceBatch::Accept(std::string_view frame, Job& job) {
    if (frame.size() < 9 || frame.front() != 7) {
        return false;
    }
    const auto index  = LoadU32(frame.data() + 1);
    const auto offset = LoadU32(frame.data() + 5);
    const auto piece  = std::lower_bound(
        pieces_.begin(),
        pieces_.end(),
        index,
        [](const PendingPiece& candidate, std::uint32_t key) { return candidate.index_ < key; });
    if (piece == pieces_.end() || piece->index_ != index || offset % kBlockLength != 0) {
        return false;
    }
    const auto requestIndex = piece->first_request_ + offset / kBlockLength;
    if (requestIndex >= sent_) {
        return false;
    }
    const auto& request = requests_[requestIndex];
    if (request.piece_ != index || frame.size() - 9 != request.length_ || received_[requestIndex]) {
        return false;
    }

    std::memcpy(data_.data() + piece->payload_offset_ + offset, frame.data() + 9, request.length_);
    received_[requestIndex] = 1;
    ++answered_;
    if (--piece->remaining_ != 0 || job.StopFlag().load(std::memory_order_relaxed)) {
        return true;
    }

    const std::string_view payload(
        data_.data() + piece->payload_offset_, swarm_.meta_.PieceSize(piece->index_));
    if (!swarm_.meta_.Verify(piece->index_, payload)) {
        throw std::runtime_error("Torrent peer sent a corrupt piece");
    }
    try {
        swarm_.Save(job, piece->index_, std::span(payload));
        piece->stored_ = true;
    } catch (...) {
        job.Close(std::current_exception());
        throw;
    }
    return true;
}

/**
 * @brief Counts outstanding requests even when responses arrive out of order.
 * @return Number of pending responses.
 */
std::size_t PieceBatch::Outstanding() const noexcept {
    return sent_ - answered_;
}

/**
 * @brief Makes unverified or unwritten pieces available to other peers.
 */
void PieceBatch::Release() {
    for (const auto& piece : pieces_) {
        if (!piece.stored_) {
            swarm_.Release(piece.index_);
        }
    }
    pieces_.clear();
}

}
