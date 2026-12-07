/**
 * @file session.h
 * @brief Owns listening sockets, transfer workers, and active swarm registration.
 */

#ifndef XOS_TORRENT_SESSION_H
#define XOS_TORRENT_SESSION_H

#include "job.h"
#include "request.h"
#include "settings.h"
#include "socket.h"
#include "digest.h"

#include <future>
#include <map>
#include <thread>

namespace XOS::Torrent::Detail {

/** @brief One asynchronous transfer and the state needed to stop it. */
struct Worker {
    /** @brief Transfer state kept alive until its worker exits. */
    std::shared_ptr<Job> job_;
    /** @brief Owns the asynchronous worker. */
    std::future<void> task_;
};

/** @brief Coordinates transfer ownership and inbound routing for a client. */
class Session {
public:

    /** @brief Binds the listener and starts accepting peers. */
    explicit Session(const Settings& settings);

    /** @brief Stops peers and waits for workers before releasing storage. */
    ~Session();

    /** @brief Schedules a download without waiting for files or network I/O. */
    [[nodiscard]] std::shared_ptr<Job> Submit(Request&& request);

    /** @brief Returns the actual listening port in host byte order. */
    [[nodiscard]] std::uint16_t ListenPort() const noexcept;

private:

    /** @brief Accepts and bounds concurrent inbound peer connections. */
    void Accept();

    /** @brief Routes an inbound connection by the hash in its handshake. */
    void Route(Socket&& peer);

    /** @brief Reads the source, checks existing data, and schedules missing pieces. */
    void Run(Job& job, const Request& request, const std::shared_ptr<Job>& owner);

    /** @brief Registers one identity and rejects conflicting active requests. */
    void Register(const Digest& hash, const std::shared_ptr<Job>& job);

    /** @brief Removes a failed or canceled identity after its worker has stopped writing. */
    void Unregister(const Digest& hash, const Job& job);

    /** @brief Immutable networking and concurrency settings. */
    const Settings settings_;
    /** @brief Session identifier advertised to peers and trackers. */
    const Digest peer_id_;
    /** @brief Listening socket, open from construction through shutdown. */
    const Socket listener_;
    /** @brief Assigned listening port. */
    const std::uint16_t port_;
    /** @brief Interrupt signal for listener and unattached peers. */
    std::atomic_bool stopping_ = false;
    /** @brief Protects the shared worker list and swarm registry. */
    std::mutex mutex_;
    /** @brief Currently running transfers and workers awaiting reaping. */
    std::vector<Worker> downloads_;
    /** @brief Active and seeding transfers routed by their v1 wire identity. */
    std::map<Digest, std::shared_ptr<Job>> registered_;
    /** @brief Accept loop. It owns and joins the inbound peer workers. */
    std::thread accept_;
};

}

#endif
