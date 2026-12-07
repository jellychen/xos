/**
 * @file peer-transfer.h
 * @brief Downloads metadata and pieces and serves verified files to other clients.
 */

#ifndef XOS_TORRENT_PEER_TRANSFER_H
#define XOS_TORRENT_PEER_TRANSFER_H

#include "swarm.h"
#include "wire.h"

namespace XOS::Torrent::Detail {

/** @brief Fetches and verifies the info dictionary via BEP 9 from one peer. */
[[nodiscard]] std::string
FetchInfo(const Peer& endpoint, const Digest& hash, const Digest& id, const std::atomic_bool& stop);

/** @brief Uses an outgoing peer connection to download available pieces. */
void DownloadPieces(const Peer& endpoint, const Digest& id, Swarm& swarm, Job& job);

/** @brief Serves the complete payload and metadata on a verified incoming connection. */
void SeedPeer(
    Socket&&                socket,
    const Handshake&        handshake,
    const Digest&           id,
    Swarm&                  swarm,
    const std::atomic_bool& stop);

}

#endif
