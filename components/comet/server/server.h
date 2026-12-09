/**
 * @file server.h
 * @brief Exposes the asynchronous Comet push server.
 */

#ifndef XOS_COMET_SERVER_SERVER_H
#define XOS_COMET_SERVER_SERVER_H

#include "push-result.h"
#include "server-options.h"
#include "../event.h"
#include "../state.h"

#include <memory>
#include <span>

namespace XOS::Comet {

namespace Detail {
class ServerGroup;
}

/**
 * @brief Validate borrowed credentials on the server I/O thread. False rejects the connection.
 */
using Authenticator =
    std::function<bool(std::string_view sessionId, std::string_view verification)>;

/**
 * @brief Listens and pushes to authenticated sessions on a dedicated native I/O loop.
 * @details Public operations can overlap while the server is alive. Callbacks run serially on
 *          the I/O worker and may call public operations. Coordinate destruction with concurrent
 *          callers. Create a fresh instance after a successful Start and final stop.
 */
class Server final {
public:

    /**
     * @brief Configure a listener and its passphrase registry.
     * @param options Bind endpoint, limits and deadlines.
     * @param events Optional observer of server events.
     * @param authenticate Optional additional session validator. Exceptions reject authentication.
     * @throws std::invalid_argument If options are invalid.
     */
    explicit Server(
        const ServerOptions& options,
        const EventHandler&  events       = {},
        const Authenticator& authenticate = {});

    /**
     * @brief Request shutdown and join the worker when called off the I/O thread.
     */
    ~Server();

    Server(const Server&)            = delete;
    Server& operator=(const Server&) = delete;

    /**
     * @brief Start listening asynchronously. LISTENING supplies the bound port.
     * @return Error if the worker could not start or already started.
     */
    [[nodiscard]] std::error_code Start();

    /**
     * @brief Request asynchronous shutdown and reject subsequent pushes.
     */
    void Stop() noexcept;

    /**
     * @brief Read the endpoint's lifecycle state from any thread.
     * @return Atomic state snapshot.
     */
    [[nodiscard]] State GetState() const noexcept;

    /**
     * @brief Query the number of distinct authenticated sessions.
     * @return Snapshot of online sessions, including sessions awaiting a heartbeat decision.
     */
    [[nodiscard]] std::size_t GetOnlineCount() const noexcept;

    /**
     * @brief Insert a passphrase or reset the expiry of an existing passphrase.
     * @param passphrase Nonempty, exact verification bytes clients may present.
     * @param ttl Positive lifetime, or zero to use the configured default.
     * @return Immediate validation or registry-capacity error.
     */
    [[nodiscard]] std::error_code SetPassphrase(
        std::string_view          passphrase,
        std::chrono::milliseconds ttl = {});

    /**
     * @brief Remove a passphrase from subsequent authentication attempts.
     * @param passphrase Exact bytes registered with SetPassphrase.
     * @return True when an entry was removed.
     */
    bool RemovePassphrase(std::string_view passphrase) noexcept;

    /**
     * @brief Queue a text push for the current owner of a session.
     * @param sessionId Nonempty target identifier.
     * @param text Borrowed text bytes, copied during submission.
     * @param compression Wire encoding to try.
     * @param completion Optional transport admission callback.
     * @return Immediate validation or backpressure error, or success once posted.
     */
    [[nodiscard]] std::error_code PushText(
        std::string_view   sessionId,
        std::string_view   text,
        Compression        compression = Compression::NONE,
        const PushHandler& completion  = {});

    /**
     * @brief Queue a binary push for the current owner of a session.
     * @param sessionId Nonempty target identifier.
     * @param data Borrowed bytes, copied during submission.
     * @param compression Wire encoding to try.
     * @param completion Optional transport admission callback.
     * @return Immediate validation or backpressure error, or success once posted.
     */
    [[nodiscard]] std::error_code PushBinary(
        std::string_view           sessionId,
        std::span<const std::byte> data,
        Compression                compression = Compression::NONE,
        const PushHandler&         completion  = {});

    /**
     * @brief Queue a text push for all sessions online when the request is processed.
     * @param text Borrowed text bytes, copied during submission.
     * @param compression Wire encoding to try.
     * @param completion Optional per-request admission summary callback.
     * @return Immediate submission status.
     */
    [[nodiscard]] std::error_code BroadcastText(
        std::string_view   text,
        Compression        compression = Compression::NONE,
        const PushHandler& completion  = {});

    /**
     * @brief Queue a binary push for all sessions online when the request is processed.
     * @param data Borrowed bytes, copied during submission.
     * @param compression Wire encoding to try.
     * @param completion Optional per-request admission summary callback.
     * @return Immediate submission status.
     */
    [[nodiscard]] std::error_code BroadcastBinary(
        std::span<const std::byte> data,
        Compression                compression = Compression::NONE,
        const PushHandler&         completion  = {});

private:

    /**
     * @brief Shared worker state retained during asynchronous teardown.
     */
    std::shared_ptr<Detail::ServerGroup> group_;
};

}  // namespace XOS::Comet

#endif
