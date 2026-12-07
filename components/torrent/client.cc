/**
 * @file client.cc
 * @brief Implements the owning BitTorrent client and the shared download entry point.
 */

#include "client.h"

#include "session.h"

#include <system_error>

namespace XOS::Torrent {

namespace {

/**
 * @brief Interprets the text accepted by the two convenience entry points.
 * @param text UTF-8 path or magnet URI borrowed during submission.
 * @return Owned source for the transfer worker.
 * @throws std::system_error The source is empty or contains a null byte.
 */
Source ParseSource(std::string_view text) {
    if (text.empty() || text.find('\0') != text.npos) {
        throw std::system_error(
            std::make_error_code(std::errc::invalid_argument), "Expected a torrent path or magnet");
    }
    if (text.starts_with("magnet:")) {
        return Source::FromMagnet(text);
    }
    const std::u8string utf8(text.begin(), text.end());
    return Source::FromFile(std::filesystem::path(utf8));
}

}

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
 * @brief Runs the same download as the background overload and waits for completion.
 * @param source UTF-8 .torrent path or magnet URI.
 * @param destination Directory selected for the payload.
 * @param peers Optional initial peer endpoints.
 * @return Completed transfer for progress or seeding control.
 */
Transfer Client::Download(
    std::string_view             source,
    const std::filesystem::path& destination,
    std::span<const Peer>        peers) {
    auto transfer = DownloadAsync(source, destination, peers);
    transfer.Wait();
    return transfer;
}

/**
 * @brief Parses the source text and queues the transfer.
 * @param source UTF-8 .torrent path or magnet URI.
 * @param destination Directory selected for the payload.
 * @param peers Optional initial peer endpoints.
 * @return Handle to the background transfer.
 */
Transfer Client::DownloadAsync(
    std::string_view             source,
    const std::filesystem::path& destination,
    std::span<const Peer>        peers) {
    return DownloadAsync(ParseSource(source), destination, peers);
}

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
 * @brief Reads the already-assigned listening port.
 * @return Local TCP port.
 */
std::uint16_t Client::ListenPort() const noexcept {
    return session_->ListenPort();
}

}
