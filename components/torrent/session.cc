/**
 * @file session.cc
 * @brief Implements a cross-platform BitTorrent session and shared transfer lifecycle.
 */

#include "session.h"

#include "dht.h"
#include "peer-transfer.h"
#include "tracker.h"

#include <algorithm>
#include <chrono>
#include <future>
#include <optional>
#include <random>
#include <stdexcept>
#include <system_error>
#include <tuple>
#include <utility>

namespace XOS::Torrent::Detail {

namespace {

using namespace std::chrono_literals;

/**
 * @brief Total piece buffer budget for the active connections of one download.
 */
constexpr std::size_t kPieceBufferBudget = 32 * 1024 * 1024;

/**
 * @brief Bounds the memory retained by submissions that have not started.
 */
constexpr std::size_t kMaxQueuedDownloads = 256;

/**
 * @brief Returns a random 20-byte peer id with a stable product prefix.
 */
Digest MakePeerId() {
    Digest                     id;
    constexpr std::string_view kPrefix = "-XO0100-";
    std::copy(kPrefix.begin(), kPrefix.end(), id.begin());
    std::random_device random;
    for (auto index = kPrefix.size(); index < id.size(); ++index) {
        id[index] = static_cast<char>(random() & 255);
    }
    return id;
}

/**
 * @brief Validates limits before opening a listener or allocating workers.
 */
const Settings& Validate(const Settings& settings) {
    if (settings.download_peers_ == 0 || settings.download_peers_ > 32 ||
        settings.upload_peers_ == 0 || settings.upload_peers_ > 128 ||
        settings.active_downloads_ == 0 || settings.active_downloads_ > 64 ||
        settings.dht_bootstrap_.size() > 16) {
        throw std::invalid_argument("Torrent worker limits are outside the supported range");
    }
    return settings;
}

/**
 * @brief Merges tracker peers and caps repeated, empty, or invalid candidates.
 */
void AddPeers(std::vector<Peer>& peers, std::vector<Peer>&& incoming) {
    for (auto& peer : incoming) {
        if (peers.size() >= 256) {
            break;
        }
        if (peer.port_ != 0 && !peer.address_.empty() &&
            std::none_of(peers.begin(), peers.end(), [&peer](const Peer& known) {
                return known.port_ == peer.port_ && known.address_ == peer.address_;
            })) {
            peers.push_back(std::move(peer));
        }
    }
}

/**
 * @brief Polls known trackers until a nonempty peer list is found.
 */
void FindPeers(
    const std::vector<std::string>& trackers,
    const Announce&                 announce,
    const std::atomic_bool&         stop,
    std::vector<Peer>&              peers,
    Job&                            job) {
    for (const auto& tracker : trackers) {
        if (stop.load()) {
            return;
        }
        try {
            auto       found    = Discover(tracker, announce, stop);
            const bool hasPeers = !found.empty();
            AddPeers(peers, std::move(found));
            if (hasPeers) {
                return;
            }
        } catch (const std::exception& error) {
            job.ReportPeerFailure(error.what());
        }
    }
}

/**
 * @brief Bounds waits between discovery and connection attempts without busy polling.
 */
void RetryDelay(Job& job, std::string_view reason) {
    const auto deadline = std::chrono::steady_clock::now() + job.RecordRetry(reason);
    while (!job.StopFlag().load() && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_until(std::min(deadline, std::chrono::steady_clock::now() + 100ms));
    }
}

/**
 * @brief Obtains the first verified magnet metadata while interrupting slower requests.
 * @param peers Bounded batch of candidate endpoints.
 * @param hash Expected info hash.
 * @param id Local peer id.
 * @param job Transfer owning the result and failure diagnostics.
 * @return Verified info dictionary, or empty when all attempts failed.
 */
std::string
ReadMetadataBatch(std::span<const Peer> peers, const Digest& hash, const Digest& id, Job& job) {
    std::atomic_bool               received = false;
    std::mutex                     mutex;
    std::string                    result;
    std::vector<std::future<void>> tasks;
    tasks.reserve(peers.size());
    for (const auto& peer : peers) {
        tasks.emplace_back(
            std::async(std::launch::async, [&peer, &hash, &id, &job, &mutex, &result, &received] {
                try {
                    auto info = FetchInfo(peer, hash, id, StopSignal(job.StopFlag(), &received));
                    const std::lock_guard lock(mutex);
                    if (!received.load(std::memory_order_relaxed)) {
                        result = std::move(info);
                        received.store(true, std::memory_order_relaxed);
                    }
                } catch (const std::exception& error) {
                    if (!received.load(std::memory_order_relaxed)) {
                        job.ReportPeerFailure(error.what());
                    }
                }
            }));
    }
    for (auto& task : tasks) {
        task.get();
    }
    return result;
}

/**
 * @brief Tries candidates as soon as a connection slot becomes free.
 * @param peers Borrowed sequence of candidate endpoints.
 * @param parallel Maximum number of simultaneous connections.
 * @param id Local peer identity.
 * @param swarm Shared piece scheduler and destination.
 * @param job Transfer that owns the progress and stop signal.
 */
void DownloadFromPeers(
    std::span<const Peer> peers,
    std::size_t           parallel,
    const Digest&         id,
    Swarm&                swarm,
    Job&                  job) {
    const auto slots = std::min(parallel, peers.size());
    if (slots == 0) {
        return;
    }

    const auto windowLimit =
        std::min(kMaxBlockRequests, kPieceBufferBudget / slots / (2 * kBlockLength));
    std::atomic_size_t             next = 0;
    std::vector<std::future<void>> tasks;
    tasks.reserve(slots);
    for (std::size_t slot = 0; slot < slots; ++slot) {
        tasks.emplace_back(std::async(std::launch::async, [&] {
            while (!job.StopFlag().load(std::memory_order_relaxed) && !swarm.IsComplete()) {
                const auto candidate = next.fetch_add(1, std::memory_order_relaxed);
                if (candidate >= peers.size()) {
                    return;
                }
                try {
                    DownloadPieces(peers[candidate], id, swarm, job, windowLimit);
                } catch (const std::exception& error) {
                    // A failed connection frees its slot immediately for the next candidate.
                    if (!swarm.IsComplete()) {
                        job.ReportPeerFailure(error.what());
                    }
                }
            }
        }));
    }
    for (auto& task : tasks) {
        task.get();
    }
}

}

/**
 * @brief Binds a listener synchronously so callers can immediately advertise its port.
 */
Session::Session(const Settings& settings)
    : settings_(Validate(settings)),
      peer_id_(MakePeerId()),
      listener_(Socket::Listen(settings_.listen_)),
      port_(listener_.Port()),
      active_(settings_.active_downloads_),
      accept_([this] { Accept(); }) {
}

/**
 * @brief Cancels queued transfers and stops all live network and storage work.
 */
Session::~Session() {
    {
        const std::lock_guard lock(mutex_);
        stopping_.store(true);
        for (const auto& queued : pending_) {
            queued.job_->Cancel();
        }
        pending_.clear();
        for (const auto& job : active_) {
            if (job) {
                job->Cancel();
            }
        }
        for (const auto& entry : registered_) {
            entry.second->Cancel();
        }
    }
    work_ready_.notify_all();
    accept_.join();
    for (auto& worker : workers_) {
        worker.join();
    }
}

/**
 * @brief Enqueues a job, creating an idle slot on demand up to the session's limit.
 * @param request Source, destination, and optional initial peers.
 * @return The shared result state retained by the caller and the queue.
 * @throws std::system_error The queue is full or a required worker could not start.
 */
std::shared_ptr<Job> Session::Submit(Request&& request) {
    // Relative paths belong to the caller's working directory at submission, even if queued.
    auto* file = std::get_if<std::filesystem::path>(&request.source_.value_);
    if (file != nullptr && !file->empty() && file->is_relative()) {
        *file = std::filesystem::absolute(*file);
    }
    if (!request.destination_.empty() && request.destination_.is_relative()) {
        request.destination_ = std::filesystem::absolute(request.destination_);
    }
    auto job = std::make_shared<Job>();
    {
        const std::lock_guard lock(mutex_);
        std::erase_if(registered_, [](const auto& entry) { return entry.second->IsCanceled(); });
        if (pending_.size() == kMaxQueuedDownloads) {
            std::erase_if(
                pending_, [](const QueuedDownload& queued) { return queued.job_->IsCanceled(); });
        }
        if (pending_.size() == kMaxQueuedDownloads) {
            throw std::system_error(
                std::make_error_code(std::errc::resource_unavailable_try_again),
                "Torrent client's download queue is full");
        }

        const auto slots = workers_.size();
        if (slots < active_.size() && slots <= active_count_ + pending_.size()) {
            workers_.emplace_back([this, slots] { Work(slots); });
        }
        pending_.push_back({job, std::move(request)});
    }
    work_ready_.notify_one();
    return job;
}

/**
 * @brief Claims waiting jobs in submission order and runs them without holding the session lock.
 * @param slot Index of this worker in the active job list.
 */
void Session::Work(std::size_t slot) {
    std::unique_lock lock(mutex_);
    for (;;) {
        work_ready_.wait(lock, [this] { return stopping_.load() || !pending_.empty(); });
        if (stopping_.load()) {
            return;
        }
        auto current = std::move(pending_.front());
        pending_.pop_front();
        if (!current.job_->Start()) {
            // Cancellation before dequeue has already published the result.
            continue;
        }
        active_[slot] = current.job_;
        ++active_count_;
        lock.unlock();
        try {
            Run(*current.job_, current.request_, current.job_);
        } catch (...) {
            current.job_->Close(std::current_exception());
        }
        lock.lock();
        active_[slot].reset();
        --active_count_;
    }
}

/**
 * @brief Reads the assigned port without a network or worker round trip.
 */
std::uint16_t Session::ListenPort() const noexcept {
    return port_;
}

/**
 * @brief Accepts peers and reaps completed upload workers between accepts.
 */
void Session::Accept() {
    std::vector<std::future<void>> uploads;
    try {
        uploads.reserve(settings_.upload_peers_);
        while (!stopping_.load()) {
            auto socket = listener_.Accept(stopping_);
            std::erase_if(uploads, [](const std::future<void>& task) {
                return task.wait_for(0s) == std::future_status::ready;
            });
            if (socket.IsOpen() && uploads.size() < settings_.upload_peers_) {
                uploads.emplace_back(
                    std::async(std::launch::async, [this, peer = std::move(socket)]() mutable {
                        try {
                            Route(std::move(peer));
                        } catch (const std::exception&) {
                            // A peer can disconnect or send an invalid frame at any point.
                        }
                    }));
            }
        }
    } catch (const std::exception&) {
        // Shutdown interrupts the listener. Existing uploads are joined before leaving.
    }
}

/**
 * @brief Serves an active seed after matching its incoming handshake.
 */
void Session::Route(Socket&& peer) {
    const auto handshake = ReceiveHandshake(peer, stopping_);
    if (handshake.peer_ == peer_id_) {
        return;
    }
    std::shared_ptr<Job> job;
    {
        const std::lock_guard lock(mutex_);
        const auto            entry = registered_.find(handshake.hash_);
        if (entry != registered_.end()) {
            job = entry->second;
        }
    }
    if (job) {
        const auto swarm = job->Seed();
        if (swarm) {
            SeedPeer(std::move(peer), handshake, peer_id_, *swarm, job->StopFlag());
        }
    }
}

/**
 * @brief Registers a single active writer for a swarm in this session.
 */
void Session::Register(const Digest& hash, const std::shared_ptr<Job>& job) {
    const std::lock_guard lock(mutex_);
    const auto [entry, inserted] = registered_.try_emplace(hash, job);
    if (inserted) {
        return;
    }
    if (!entry->second->IsCanceled()) {
        throw std::system_error(
            std::make_error_code(std::errc::operation_in_progress),
            "Torrent is already active in this client");
    }
    // A queued request can become runnable after the earlier seed was canceled.
    entry->second = job;
}

/**
 * @brief Erases this transfer's identity without disturbing a newer registration.
 */
void Session::Unregister(const Digest& hash, const Job& job) {
    const std::lock_guard lock(mutex_);
    const auto            entry = registered_.find(hash);
    if (entry != registered_.end() && entry->second.get() == &job) {
        registered_.erase(entry);
    }
}

/**
 * @brief Resolves metadata, verifies local data, and downloads missing pieces until stopped.
 */
void Session::Run(Job& job, const Request& request, const std::shared_ptr<Job>& owner) {
    std::optional<Digest> registered;
    try {
        const auto& stop = job.StopFlag();
        if (stop.load()) {
            job.Close();
            return;
        }
        auto       peers  = request.peers_;
        const auto nodeId = Sha1(std::string_view(peer_id_.data(), peer_id_.size()));
        Metainfo   meta;
        bool       started = false;
        if (const auto* file = std::get_if<std::filesystem::path>(&request.source_.value_)) {
            meta = ReadTorrent(*file);
            Register(meta.hash_, owner);
            registered = meta.hash_;
        } else {
            const auto&              uri = std::get<std::string>(request.source_.value_);
            std::vector<std::string> trackers;
            const auto               hash = ReadMagnet(uri, trackers, peers);
            Register(hash, owner);
            registered               = hash;
            std::size_t candidate    = 0;
            auto        nextAnnounce = std::chrono::steady_clock::now();
            while (!stop.load() && meta.info_.empty()) {
                if (std::chrono::steady_clock::now() >= nextAnnounce) {
                    if (settings_.enable_trackers_) {
                        FindPeers(
                            trackers,
                            {hash,
                             peer_id_,
                             port_,
                             1,
                             0,
                             started ? AnnounceEvent::UPDATE : AnnounceEvent::STARTED},
                            stop,
                            peers,
                            job);
                        started = started || !trackers.empty();
                    }
                    if (settings_.enable_dht_ && trackers.empty() && peers.empty()) {
                        AddPeers(peers, LookupDht(hash, nodeId, settings_.dht_bootstrap_, stop));
                    }
                    nextAnnounce = std::chrono::steady_clock::now() + 30s;
                }
                if (candidate >= peers.size()) {
                    candidate = 0;
                }
                const auto count =
                    std::min({settings_.download_peers_, std::size_t{4}, peers.size() - candidate});
                if (count != 0) {
                    auto info = ReadMetadataBatch(
                        std::span<const Peer>(peers).subspan(candidate, count),
                        hash,
                        peer_id_,
                        job);
                    if (!info.empty()) {
                        meta           = ReadInfo(std::move(info));
                        meta.trackers_ = std::move(trackers);
                        break;
                    }
                    candidate += count;
                }
                if (candidate >= peers.size()) {
                    RetryDelay(job, "Waiting for peers that can provide metadata");
                }
            }
        }

        if (!stop.load()) {
            const auto swarm = std::make_shared<Swarm>(std::move(meta), request.destination_);
            swarm->Check(job);
            const auto existing = job.GetProgress().completed_bytes_;
            job.SetPhase(Phase::DOWNLOADING, swarm->meta_.payload_size_);
            // Bound aggregate piece buffers across concurrent peer connections.
            const auto bufferPerPeer = std::max<std::size_t>(
                swarm->meta_.piece_length_, 2 * kDefaultBlockRequests * kBlockLength);
            const auto memoryLimit  = kPieceBufferBudget / bufferPerPeer;
            const auto parallel     = std::min<std::size_t>(settings_.download_peers_, memoryLimit);
            auto       nextAnnounce = std::chrono::steady_clock::now();
            while (!stop.load() && !swarm->IsComplete()) {
                if (std::chrono::steady_clock::now() >= nextAnnounce) {
                    if (settings_.enable_trackers_) {
                        const auto progress = job.GetProgress();
                        const auto left     = progress.total_bytes_ - progress.completed_bytes_;
                        FindPeers(
                            swarm->meta_.trackers_,
                            {swarm->meta_.hash_,
                             peer_id_,
                             port_,
                             static_cast<std::uint64_t>(left),
                             static_cast<std::uint64_t>(progress.completed_bytes_ - existing),
                             started ? AnnounceEvent::UPDATE : AnnounceEvent::STARTED},
                            stop,
                            peers,
                            job);
                        started = started || !swarm->meta_.trackers_.empty();
                    }
                    if (settings_.enable_dht_ && !swarm->meta_.private_ && peers.empty()) {
                        AddPeers(
                            peers,
                            LookupDht(swarm->meta_.hash_, nodeId, settings_.dht_bootstrap_, stop));
                    }
                    nextAnnounce = std::chrono::steady_clock::now() + 30s;
                }
                DownloadFromPeers(peers, parallel, peer_id_, *swarm, job);
                if (!stop.load() && !swarm->IsComplete()) {
                    RetryDelay(job, "Waiting for peers that can provide the remaining pieces");
                }
            }
            if (!stop.load() && swarm->IsComplete()) {
                job.Complete(swarm, swarm->storage_.Finish());
                if (settings_.enable_trackers_) {
                    std::vector<Peer> unused;
                    FindPeers(
                        swarm->meta_.trackers_,
                        {swarm->meta_.hash_,
                         peer_id_,
                         port_,
                         0,
                         static_cast<std::uint64_t>(swarm->meta_.payload_size_ - existing),
                         started ? AnnounceEvent::COMPLETED : AnnounceEvent::STARTED},
                        stop,
                        unused,
                        job);
                }
                return;
            }
        }
        if (registered) {
            Unregister(*registered, job);
        }
        job.Close();
    } catch (const std::invalid_argument& error) {
        if (registered) {
            Unregister(*registered, job);
        }
        job.Close(
            job.StopFlag().load()
                ? std::exception_ptr{}
                : std::make_exception_ptr(
                      std::system_error(
                          std::make_error_code(std::errc::invalid_argument), error.what())));
    } catch (...) {
        if (registered) {
            Unregister(*registered, job);
        }
        job.Close(job.StopFlag().load() ? std::exception_ptr{} : std::current_exception());
    }
}

}
