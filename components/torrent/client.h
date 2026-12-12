/**
 * @file client.h
 * @brief Exposes a shared BitTorrent session and its download entry points.
 */

#ifndef XOS_TORRENT_CLIENT_H
#define XOS_TORRENT_CLIENT_H

#include "peer.h"
#include "settings.h"
#include "source.h"
#include "transfer.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string_view>

namespace XOS::Torrent {

/**
 * @brief Runs concurrent BitTorrent downloads and seeds them from one session.
 * @details Keep the client alive while its transfers are active. Public operations can be called
 *          concurrently. Destruction stops its transfers and waits for the session to shut down.
 *          On unsupported builds construction is inert. DownloadAsync returns a failed transfer
 *          with operation_not_supported. Download reports the same error through Wait.
 */
class Client {
public:

    /**
     * @brief Starts the shared network session.
     * @param settings Network settings for this client.
     * @throws std::exception The settings are invalid or the session cannot be created.
     */
    explicit Client(const Settings& settings = {});

    /**
     * @brief Stops downloads and seeding, preserving downloaded files.
     */
    ~Client();

    Client(const Client&)            = delete;
    Client& operator=(const Client&) = delete;

    /**
     * @brief Downloads a torrent and waits until the verified files are available.
     * @param source A UTF-8 .torrent path or a magnet URI.
     * @param destination Directory for the files. Defaults to downloads in the working directory.
     * @param peers Optional peer endpoints for a local or trackerless swarm.
     * @return The finished transfer. It seeds while the client remains alive.
     */
    [[nodiscard]] Transfer Download(
        std::string_view             source,
        const std::filesystem::path& destination = "downloads",
        std::span<const Peer>        peers       = {});

    /**
     * @brief Starts a torrent download in the background.
     * @param source A UTF-8 .torrent path or a magnet URI.
     * @param destination Directory for the files. Defaults to downloads in the working directory.
     * @param peers Optional peer endpoints for a local or trackerless swarm.
     * @return A handle for checking progress, waiting, or canceling.
     * @throws std::exception The input text is invalid, the queue is full, or submission fails.
     */
    [[nodiscard]] Transfer DownloadAsync(
        std::string_view             source,
        const std::filesystem::path& destination = "downloads",
        std::span<const Peer>        peers       = {});

    /**
     * @brief Downloads and verifies a torrent on the calling thread's behalf.
     * @param source Local metadata or magnet URI.
     * @param destination Payload directory. Existing data is checked and reused.
     * @param peers Optional explicit endpoints to try at startup.
     * @return The completed transfer, which continues seeding while the client is alive.
     * @throws std::exception The transfer failed or was canceled before completion.
     */
    [[nodiscard]] Transfer Download(
        const Source&                source,
        const std::filesystem::path& destination,
        std::span<const Peer>        peers = {});

    /**
     * @brief Queues a download without waiting for the metadata, peers, or payload.
     * @param source Local metadata or magnet URI, copied before returning.
     * @param destination Payload directory, copied before returning.
     * @param peers Optional explicit endpoints, copied before returning.
     * @return A handle that can report progress, wait for completion, or stop the transfer.
     * @throws std::exception The queue is full or submission fails.
     */
    [[nodiscard]] Transfer DownloadAsync(
        const Source&                source,
        const std::filesystem::path& destination,
        std::span<const Peer>        peers = {});

    /**
     * @brief Reads the session's listening port.
     * @return The assigned port, or zero on unsupported builds.
     */
    [[nodiscard]] std::uint16_t ListenPort() const noexcept;

private:

    /**
     * @brief The one session that owns this client's network activity.
     */
    std::unique_ptr<Detail::Session> session_;
};

}

#endif
