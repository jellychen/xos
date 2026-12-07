/**
 * @file session.cc
 * @brief Implements a cross-platform BitTorrent session and shared transfer lifecycle.
 */

#include "session.h"

#include "peer-transfer.h"
#include "tracker.h"

#include <algorithm>
#include <chrono>
#include <optional>
#include <random>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace XOS::Torrent::Detail {

namespace {

using namespace std::chrono_literals;

/** @brief Returns a random 20-byte peer id with a stable product prefix. */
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

/** @brief Validates limits before opening a listener or allocating workers. */
const Settings& Validate(const Settings& settings) {
    if (settings.download_peers_ == 0 || settings.download_peers_ > 32 ||
        settings.upload_peers_ == 0 || settings.upload_peers_ > 128 ||
        settings.active_downloads_ == 0 || settings.active_downloads_ > 64) {
        throw std::invalid_argument("Torrent worker limits are outside the supported range");
    }
    return settings;
}

/** @brief Merges tracker peers and caps repeated, empty, or invalid candidates. */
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

/** @brief Polls known trackers until a nonempty peer list is found. */
void FindPeers(
    const std::vector<std::string>& trackers,
    const Announce&                 announce,
    const std::atomic_bool&         stop,
    std::vector<Peer>&              peers) {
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
        } catch (const std::exception&) {
            // Trackers are independent discovery sources. A failure cannot stop an active swarm.
        }
    }
}

/** @brief Bounds waits between discovery and connection attempts without busy polling. */
void RetryDelay(const std::atomic_bool& stop) {
    for (unsigned tick = 0; tick < 10 && !stop.load(); ++tick) {
        std::this_thread::sleep_for(100ms);
    }
}

/** @brief Runs up to the configured number of peer connections for one batch. */
void DownloadBatch(std::span<const Peer> peers, const Digest& id, Swarm& swarm, Job& job) {
    std::vector<std::future<void>> tasks;
    tasks.reserve(peers.size());
    for (const auto& peer : peers) {
        tasks.emplace_back(std::async(std::launch::async, [&peer, &id, &swarm, &job] {
            try {
                DownloadPieces(peer, id, swarm, job);
            } catch (const std::exception&) {
                // A bad or departed peer releases its piece claim for another connection.
            }
        }));
    }
    for (auto& task : tasks) {
        task.get();
    }
}

}

/** @brief Binds a listener synchronously so callers can immediately advertise its port. */
Session::Session(const Settings& settings)
    : settings_(Validate(settings)),
      peer_id_(MakePeerId()),
      listener_(Socket::Listen(settings_.listen_)),
      port_(listener_.Port()),
      accept_([this] { Accept(); }) {
}

/** @brief Stops all network work and joins workers outside the registry lock. */
Session::~Session() {
    stopping_.store(true);
    std::vector<Worker> workers;
    {
        const std::lock_guard lock(mutex_);
        workers.swap(downloads_);
        for (const auto& entry : registered_) {
            entry.second->Cancel();
        }
        for (const auto& worker : workers) {
            worker.job_->Cancel();
        }
    }
    accept_.join();
    workers.clear();
}

/** @brief Submits a transfer while enforcing the session's concurrent download limit. */
std::shared_ptr<Job> Session::Submit(Request&& request) {
    auto                  job = std::make_shared<Job>();
    const std::lock_guard lock(mutex_);
    std::erase_if(downloads_, [](const Worker& worker) {
        return worker.task_.wait_for(0s) == std::future_status::ready;
    });
    std::erase_if(registered_, [](const auto& entry) {
        return entry.second->GetProgress().phase_ == Phase::CANCELED && !entry.second->Seed();
    });
    if (downloads_.size() == settings_.active_downloads_) {
        throw std::runtime_error("Torrent client has reached its concurrent download limit");
    }

    // Reserve before launching a worker that may need this same registry mutex.
    downloads_.reserve(downloads_.size() + 1);
    auto task = std::async(
        std::launch::async, [this, job, request = std::move(request)] { Run(*job, request, job); });
    downloads_.push_back({job, std::move(task)});
    return job;
}

/** @brief Reads the assigned port without a network or worker round trip. */
std::uint16_t Session::ListenPort() const noexcept {
    return port_;
}

/** @brief Accepts peers and reaps completed upload workers between accepts. */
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

/** @brief Serves an active seed after matching its incoming handshake. */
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

/** @brief Registers a single active writer for a swarm in this session. */
void Session::Register(const Digest& hash, const std::shared_ptr<Job>& job) {
    const std::lock_guard lock(mutex_);
    if (!registered_.emplace(hash, job).second) {
        throw std::runtime_error("Torrent is already active in this client");
    }
}

/** @brief Erases this transfer's identity without disturbing a newer registration. */
void Session::Unregister(const Digest& hash, const Job& job) {
    const std::lock_guard lock(mutex_);
    const auto            entry = registered_.find(hash);
    if (entry != registered_.end() && entry->second.get() == &job) {
        registered_.erase(entry);
    }
}

/** @brief Resolves metadata, verifies local data, and downloads missing pieces until stopped. */
void Session::Run(Job& job, const Request& request, const std::shared_ptr<Job>& owner) {
    std::optional<Digest> registered;
    try {
        auto        peers = request.peers_;
        const auto& stop  = job.StopFlag();
        Metainfo    meta;
        if (const auto* file = std::get_if<std::filesystem::path>(&request.source_.value_)) {
            meta = ReadTorrent(*file);
            Register(meta.hash_, owner);
            registered = meta.hash_;
        } else {
            const auto&              uri = std::get<std::string>(request.source_.value_);
            std::vector<std::string> trackers;
            const auto               hash = ReadMagnet(uri, trackers, peers);
            Register(hash, owner);
            registered = hash;
            job.SetPhase(Phase::FETCHING_METADATA);
            auto nextAnnounce = std::chrono::steady_clock::now();
            while (!stop.load() && meta.info_.empty()) {
                if (settings_.enable_trackers_ &&
                    std::chrono::steady_clock::now() >= nextAnnounce) {
                    FindPeers(trackers, {hash, peer_id_, port_, 1}, stop, peers);
                    nextAnnounce = std::chrono::steady_clock::now() + 30s;
                }
                for (const auto& endpoint : peers) {
                    if (stop.load()) {
                        break;
                    }
                    std::string info;
                    try {
                        info = FetchInfo(endpoint, hash, peer_id_, stop);
                    } catch (const std::exception&) {
                        continue;
                    }
                    meta = ReadInfo(std::move(info));
                    if (!meta.private_) {
                        meta.trackers_ = std::move(trackers);
                    }
                    break;
                }
                if (meta.info_.empty()) {
                    RetryDelay(stop);
                }
            }
        }

        if (!stop.load()) {
            const auto swarm = std::make_shared<Swarm>(std::move(meta), request.destination_);
            swarm->Check(job);
            job.SetPhase(Phase::DOWNLOADING, swarm->meta_.payload_size_);
            // Bound aggregate piece buffers across concurrent peer connections.
            const auto memoryLimit = 32 * 1024 * 1024 / swarm->meta_.piece_length_;
            const auto parallel = std::min<std::size_t>(settings_.download_peers_, memoryLimit);
            std::size_t cursor       = 0;
            auto        nextAnnounce = std::chrono::steady_clock::now();
            while (!stop.load() && !swarm->IsComplete()) {
                if (settings_.enable_trackers_ &&
                    std::chrono::steady_clock::now() >= nextAnnounce) {
                    const auto progress = job.GetProgress();
                    const auto left     = progress.total_bytes_ - progress.completed_bytes_;
                    FindPeers(
                        swarm->meta_.trackers_,
                        {swarm->meta_.hash_, peer_id_, port_, static_cast<std::uint64_t>(left)},
                        stop,
                        peers);
                    nextAnnounce = std::chrono::steady_clock::now() + 30s;
                }
                if (cursor >= peers.size()) {
                    cursor = 0;
                }
                const auto count = std::min(parallel, peers.size() - cursor);
                if (count != 0) {
                    DownloadBatch(
                        std::span<const Peer>(peers).subspan(cursor, count), peer_id_, *swarm, job);
                    cursor += count;
                }
                if (!swarm->IsComplete() && cursor >= peers.size()) {
                    RetryDelay(stop);
                }
            }
            if (!stop.load() && swarm->IsComplete()) {
                swarm->storage_.Finish();
                job.Complete(swarm);
                if (settings_.enable_trackers_) {
                    std::vector<Peer> unused;
                    FindPeers(
                        swarm->meta_.trackers_,
                        {swarm->meta_.hash_, peer_id_, port_, 0},
                        stop,
                        unused);
                }
                return;
            }
        }
        if (registered) {
            Unregister(*registered, job);
        }
        job.Close();
    } catch (...) {
        if (registered) {
            Unregister(*registered, job);
        }
        job.Close(job.StopFlag().load() ? std::exception_ptr{} : std::current_exception());
    }
}

}
