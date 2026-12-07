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

#include <condition_variable>
#include <deque>
#include <map>
#include <thread>
#include <vector>

namespace XOS::Torrent::Detail {

/**
 * @brief Inputs and shared result for one queued transfer.
 */
struct QueuedDownload {
    /**
     * @brief Transfer state held by the queue and all public handles.
     */
    std::shared_ptr<Job> job_;
    /**
     * @brief Owned source, destination, and initial peers.
     */
    Request request_;
};

/**
 * @brief Coordinates transfer ownership and inbound routing for a client.
 */
class Session {
public:

    /**
     * @brief Binds the listener and starts accepting peers.
     */
    explicit Session(const Settings& settings);

    /**
     * @brief Stops peers and waits for workers before releasing storage.
     */
    ~Session();

    /**
     * @brief Schedules a download without waiting for files or network I/O.
     */
    [[nodiscard]] std::shared_ptr<Job> Submit(Request&& request);

    /**
     * @brief Returns the actual listening port in host byte order.
     */
    [[nodiscard]] std::uint16_t ListenPort() const noexcept;

private:

    /**
     * @brief Runs queued downloads in a reusable worker until session shutdown.
     * @param slot Index used to track and cancel the current job.
     */
    void Work(std::size_t slot);

    /**
     * @brief Accepts and bounds concurrent inbound peer connections.
     */
    void Accept();

    /**
     * @brief Routes an inbound connection by the hash in its handshake.
     */
    void Route(Socket&& peer);

    /**
     * @brief Reads the source, checks existing data, and schedules missing pieces.
     */
    void Run(Job& job, const Request& request, const std::shared_ptr<Job>& owner);

    /**
     * @brief Registers one identity and rejects conflicting active requests.
     */
    void Register(const Digest& hash, const std::shared_ptr<Job>& job);

    /**
     * @brief Removes a failed or canceled identity after its worker has stopped writing.
     */
    void Unregister(const Digest& hash, const Job& job);

    /**
     * @brief Immutable networking and concurrency settings.
     */
    const Settings settings_;
    /**
     * @brief Session identifier advertised to peers and trackers.
     */
    const Digest peer_id_;
    /**
     * @brief Listening socket, open from construction through shutdown.
     */
    const Socket listener_;
    /**
     * @brief Assigned listening port.
     */
    const std::uint16_t port_;
    /**
     * @brief Interrupt signal for listener and unattached peers.
     */
    std::atomic_bool stopping_ = false;
    /**
     * @brief Protects the download queue, worker slots, and swarm registry.
     */
    std::mutex mutex_;
    /**
     * @brief Wakes a download worker after submission or when the session shuts down.
     */
    std::condition_variable work_ready_;
    /**
     * @brief Submission-order backlog consumed when a worker slot is free.
     */
    std::deque<QueuedDownload> pending_;
    /**
     * @brief Jobs claimed by workers. Empty slots have no active download.
     */
    std::vector<std::shared_ptr<Job>> active_;
    /**
     * @brief Number of worker slots in use.
     */
    std::size_t active_count_ = 0;
    /**
     * @brief Lazily started workers retained for the life of the session.
     */
    std::vector<std::thread> workers_;
    /**
     * @brief Active and seeding transfers routed by their v1 wire identity.
     */
    std::map<Digest, std::shared_ptr<Job>> registered_;
    /**
     * @brief Accept loop. It owns and joins the inbound peer workers.
     */
    std::thread accept_;
};

}

#endif
