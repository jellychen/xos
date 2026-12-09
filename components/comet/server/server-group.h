/**
 * @file server-group.h
 * @brief Routes one logical server through independently driven listener shards.
 */

#ifndef XOS_COMET_SERVER_GROUP_H
#define XOS_COMET_SERVER_GROUP_H

#include "../engine.h"

namespace XOS::Comet::Detail {

/**
 * @brief Owns one native I/O worker for each listener port.
 */
class ServerGroup final : public std::enable_shared_from_this<ServerGroup> {
public:

    /**
     * @brief Construct a listener group.
     * @param options Shared settings.
     * @param events Server observer.
     * @param authenticate Optional additional validator.
     * @return Owned group.
     */
    static std::shared_ptr<ServerGroup> Create(
        const ServerOptions& options,
        const EventHandler&  events,
        const Authenticator& authenticate);

    /**
     * @brief Start all listeners.
     * @return First immediate start error.
     */
    std::error_code Start();

    /**
     * @brief Request bounded shutdown of every listener.
     */
    void Stop() noexcept;

    /**
     * @brief Wait for all workers, including when destroyed on a worker callback.
     */
    void Join() noexcept;

    /**
     * @brief Query the overall lifecycle.
     * @return Group state snapshot.
     */
    State GetState() const noexcept;

    /**
     * @brief Read the global online session count.
     * @return Atomic snapshot.
     */
    std::size_t OnlineCount() const noexcept;

    /**
     * @brief Route a send or atomically submit a broadcast to all workers.
     * @param session Target.
     * @param payload Data.
     * @param command Wire data type.
     * @param compression Encoding.
     * @param completion Optional result callback.
     * @return Immediate submission status.
     */
    std::error_code Push(
        std::string_view   session,
        std::string_view   payload,
        Command            command,
        Compression        compression,
        const PushHandler& completion);

    /**
     * @brief Insert or renew a token.
     * @param passphrase Token bytes.
     * @param ttl Lifetime.
     * @return Registry update status.
     */
    std::error_code SetPassphrase(std::string_view passphrase, std::chrono::milliseconds ttl);

    /**
     * @brief Remove one token.
     * @param passphrase Token bytes.
     * @return Whether it was removed.
     */
    bool RemovePassphrase(std::string_view passphrase) noexcept;

private:

    /**
     * @brief Retain the group observer.
     * @param events Borrowed observer to copy.
     */
    explicit ServerGroup(const EventHandler& events);

    /**
     * @brief Publish shard events and stop all workers after a shard failure.
     * @param event Event.
     */
    void Observe(const Event& event);

    /**
     * @brief Workers, immutable callbacks, and group start/stop serialization.
     */
    std::vector<std::shared_ptr<Engine>>            workers_;
    const EventHandler                              events_;
    const std::shared_ptr<std::atomic<std::size_t>> total_online_;
    mutable std::mutex                              mutex_;
    std::atomic<bool>                               notify_{true};
    bool                                            started_ = false;
    // Completion callbacks may reach the group in a different order than workers publish STOPPED.
    std::size_t     workers_running_ = 0;
    std::error_code stop_error_;
};

}  // namespace XOS::Comet::Detail

#endif
