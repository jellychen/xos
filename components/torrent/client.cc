/**
 * @file client.cc
 * @brief Implements the owning BitTorrent client and the shared download entry point.
 */

#include "client.h"

#include "session.h"

namespace XOS::Torrent {

/**
 * @brief Creates the native session owned by this client.
 * @param settings Network settings for all transfers.
 */
Client::Client(const Settings& settings) : session_(std::make_unique<Detail::Session>(settings)) {
}

/**
 * @brief Shuts down the client and releases its session.
 */
Client::~Client() = default;

/**
 * @brief Starts the same transfer as DownloadAsync and waits for it to finish.
 * @param source Local metadata or magnet URI.
 * @param destination Directory for the payload.
 * @param peers Optional initial peers.
 * @return The completed and still-seeding transfer.
 */
Transfer Client::Download(
    const Source&                source,
    const std::filesystem::path& destination,
    std::span<const Peer>        peers) {
    auto transfer = DownloadAsync(source, destination, peers);
    transfer.Wait();
    return transfer;
}

/**
 * @brief Copies the inputs into a queue entry and returns its transfer handle.
 * @param source Local metadata or magnet URI.
 * @param destination Directory for the payload.
 * @param peers Optional initial peers.
 * @return A handle to the transfer.
 */
Transfer Client::DownloadAsync(
    const Source&                source,
    const std::filesystem::path& destination,
    std::span<const Peer>        peers) {
    return Transfer(session_->Submit({
        source, destination, {peers.begin(), peers.end()}
    }));
}

/**
 * @brief Queries the engine's assigned listening port.
 * @return Port, or zero before listening starts.
 */
std::uint16_t Client::ListenPort() const {
    return session_->ListenPort();
}

}
