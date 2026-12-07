/**
 * @file piece-batch.h
 * @brief Owns the bounded piece claims and buffers for one outgoing peer connection.
 */

#ifndef XOS_TORRENT_PIECE_BATCH_H
#define XOS_TORRENT_PIECE_BATCH_H

#include "block-request.h"
#include "swarm.h"

#include <span>
#include <string_view>
#include <vector>

namespace XOS::Torrent::Detail {

/**
 * @brief A claimed piece and its offsets in the shared payload and request buffers.
 */
struct PendingPiece {
    /**
     * @brief Piece index on the wire.
     */
    std::uint32_t index_;
    /**
     * @brief Start of the piece in the shared payload buffer.
     */
    std::size_t payload_offset_;
    /**
     * @brief Index of the first block in the request sequence.
     */
    std::size_t first_request_;
    /**
     * @brief Number of missing blocks in this piece.
     */
    std::size_t remaining_ = 0;
    /**
     * @brief Whether this piece has already been verified and stored.
     */
    bool stored_ = false;
};

/**
 * @brief Claims and assembles pieces across a bounded window of requests.
 * @details Unstored pieces are returned to the swarm on scope exit or before starting another
 * batch.
 */
class PieceBatch {
public:

    /**
     * @brief Attaches the batch to the swarm that owns its claims.
     * @param swarm Swarm that outlives this batch.
     */
    explicit PieceBatch(Swarm& swarm) noexcept;

    /**
     * @brief Releases pending pieces when a connection fails, chokes, or is canceled.
     */
    ~PieceBatch();

    PieceBatch(const PieceBatch&)            = delete;
    PieceBatch& operator=(const PieceBatch&) = delete;

    /**
     * @brief Claims enough offered pieces to fill a request window, or one larger piece.
     * @param available Remote bitfield.
     * @param cursor Search position in the swarm, advanced after claiming.
     * @param limit Number of in-flight requests the peer accepts.
     * @return Requests valid until the next Begin call.
     */
    [[nodiscard]] std::span<const BlockRequest>
    Begin(std::string_view available, std::size_t& cursor, std::size_t limit);

    /**
     * @brief Records that a consecutive part of the batch was requested from the peer.
     * @param count Number of additional block requests sent.
     */
    void Sent(std::size_t count) noexcept;

    /**
     * @brief Copies a matching response and commits a piece as soon as it is complete.
     * @param frame Complete piece message, including the id.
     * @param job Transfer receiving progress and storage errors.
     * @return True when this response filled a previously missing block.
     * @throws std::exception A complete piece failed verification or storage.
     */
    [[nodiscard]] bool Accept(std::string_view frame, Job& job);

    /**
     * @brief Returns the number of requests still waiting for a response.
     */
    [[nodiscard]] std::size_t Outstanding() const noexcept;

    /**
     * @brief Releases unfinished pieces after a choke, without discarding the verified writes.
     */
    void Release();

private:

    /**
     * @brief Swarm owning the piece states and storage for this connection.
     */
    Swarm& swarm_;
    /**
     * @brief Claimed pieces ordered by on-wire index for response lookup.
     */
    std::vector<PendingPiece> pieces_;
    /**
     * @brief Reused wire coordinates for every block in the current batch.
     */
    std::vector<BlockRequest> requests_;
    /**
     * @brief Reused storage for the payload of all claimed pieces.
     */
    std::vector<char> data_;
    /**
     * @brief Received flags in request order, used to ignore duplicate replies.
     */
    std::vector<std::uint8_t> received_;
    /**
     * @brief Counts of requests sent and uniquely answered for the current batch.
     */
    std::size_t sent_     = 0;
    std::size_t answered_ = 0;
};

}

#endif
