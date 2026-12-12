/**
 * @file server-group.cc
 * @brief Coordinates deterministic per-session routing and multi-worker broadcast admission.
 */

#include "server-group.h"
#include "../shard.h"

#include <algorithm>
#include <stdexcept>

namespace XOS::Comet::Detail {
namespace {

/**
 * @brief Aggregates broadcast completions across workers and calls the observer exactly once.
 */
struct BroadcastCompletion {
    /**
     * @brief Remaining worker results, aggregate counts, and user observer.
     */
    std::mutex  mutex_;
    std::size_t remaining_ = 0;
    PushResult  result_;
    PushHandler handler_;

    /**
     * @brief Merge a worker result.
     * @param result Completed shard admission.
     */
    void Add(const PushResult& result) {
        PushResult final;
        {
            const std::lock_guard lock(mutex_);
            result_.targeted_ += result.targeted_;
            result_.queued_ += result.queued_;
            if (!result_.error_) {
                result_.error_ = result.error_;
            }
            if (--remaining_ != 0) {
                return;
            }
            final = result_;
        }
        handler_(final);
    }
};

}  // namespace

/**
 * @brief Retain the server event callback.
 * @param events Observer.
 */
ServerGroup::ServerGroup(const EventHandler& events)
    : events_(events), total_online_(std::make_shared<std::atomic<std::size_t>>(0)) {
}

/**
 * @brief Configure independent workers on contiguous ports.
 * @param options Server limits and listener group.
 * @param events Optional observer.
 * @param authenticate Optional credential validator.
 * @return Fully configured group.
 */
std::shared_ptr<ServerGroup> ServerGroup::Create(
    const ServerOptions& options,
    const EventHandler&  events,
    const Authenticator& authenticate) {
    const auto count = options.endpoint_.shards_;
    if (count == 0 || count > 256 || options.max_connections_ < count ||
        options.max_push_requests_ < count || options.max_push_queue_bytes_ < count ||
        options.max_transport_queue_bytes_ / count < 4096) {
        throw std::invalid_argument("invalid Comet listener shard limits");
    }
    auto group = std::shared_ptr<ServerGroup>(new ServerGroup(events));
    auto registry =
        std::make_shared<CredentialStore>(options.max_passphrases_, uv_hrtime() / 1000000);
    group->workers_.reserve(count);
    for (std::size_t shard = 0; shard < count; ++shard) {
        auto limits = options;
        limits.max_connections_ =
            options.max_connections_ / count + (shard < options.max_connections_ % count);
        limits.reserve_connections_ =
            options.reserve_connections_ / count + (shard < options.reserve_connections_ % count);
        limits.max_transport_queue_bytes_ = options.max_transport_queue_bytes_ / count +
                                            (shard < options.max_transport_queue_bytes_ % count);
        // Producer queue ceilings are group-wide; per-peer buffer limits remain unchanged.
        limits.max_push_requests_ =
            options.max_push_requests_ / count + (shard < options.max_push_requests_ % count);
        limits.max_push_queue_bytes_ =
            options.max_push_queue_bytes_ / count + (shard < options.max_push_queue_bytes_ % count);
        group->workers_.push_back(std::make_shared<Engine>(
            limits,
            [owner = std::weak_ptr<ServerGroup>(group)](const Event& event) {
                if (const auto group = owner.lock()) {
                    group->Observe(event);
                }
            },
            authenticate,
            registry,
            group->total_online_,
            shard));
    }
    return group;
}

/**
 * @brief Start the group once.
 * @return Immediate submission status.
 */
std::error_code ServerGroup::Start() {
    const std::lock_guard lock(mutex_);
    if (started_) {
        return std::make_error_code(std::errc::operation_in_progress);
    }
    started_ = true;
    for (const auto& worker : workers_) {
        if (const auto error = worker->Start()) {
            stop_error_ = error;
            for (const auto& launched : workers_) {
                launched->Stop();
            }
            return error;
        }
        ++workers_running_;
    }
    return {};
}

/**
 * @brief Stop all native listeners without waiting.
 */
void ServerGroup::Stop() noexcept {
    const std::lock_guard lock(mutex_);
    for (const auto& worker : workers_) {
        worker->Stop();
    }
}

/**
 * @brief Stop and drain all workers before releasing the public handle.
 */
void ServerGroup::Join() noexcept {
    const auto onWorker = std::any_of(workers_.begin(), workers_.end(), [](const auto& worker) {
        return worker->worker_.get_id() == std::this_thread::get_id();
    });
    if (onWorker) {
        // Joining other workers from a callback could deadlock coupled application callbacks.
        notify_.store(false, std::memory_order_release);
        Stop();
        for (const auto& worker : workers_) {
            worker->notify_.store(false, std::memory_order_relaxed);
            if (worker->worker_.joinable()) {
                worker->worker_.detach();
            }
        }
    } else {
        Stop();
        for (const auto& worker : workers_) {
            worker->Join();
        }
    }
}

/**
 * @brief Derive the group state from all listener states.
 * @return Group state snapshot.
 */
State ServerGroup::GetState() const noexcept {
    const std::lock_guard lock(mutex_);
    if (!started_) {
        return State::IDLE;
    }
    bool allListening = true;
    bool allStopped   = true;
    bool stopping     = false;
    for (const auto& worker : workers_) {
        const auto state = worker->GetState();
        allListening     = allListening && state == State::LISTENING;
        allStopped       = allStopped && (state == State::STOPPED || state == State::IDLE);
        stopping         = stopping || state == State::STOPPING || state == State::STOPPED;
    }
    return allStopped     ? State::STOPPED
           : stopping     ? State::STOPPING
           : allListening ? State::LISTENING
                          : State::STARTING;
}

/**
 * @brief Read the shared online counter.
 * @return Concurrent online snapshot.
 */
std::size_t ServerGroup::OnlineCount() const noexcept {
    return total_online_->load(std::memory_order_relaxed);
}

/**
 * @brief Share shard events and publish group shutdown once.
 * @param event Worker event.
 */
void ServerGroup::Observe(const Event& event) {
    if (!notify_.load(std::memory_order_acquire)) {
        return;
    }
    auto published = event;
    if (event.kind_ == Event::Kind::STOPPED) {
        const std::lock_guard lock(mutex_);
        if (!stop_error_ && event.error_) {
            stop_error_ = event.error_;
        }
        if (--workers_running_ != 0) {
            for (const auto& worker : workers_) {
                worker->Stop();
            }
            return;
        }
        published.error_ = stop_error_;
    }
    if (events_ && notify_.load(std::memory_order_acquire)) {
        events_(published);
    }
}

/**
 * @brief Route one push, or commit a shared broadcast to all shard queues.
 * @param session Target or empty for broadcast.
 * @param payload Application bytes.
 * @param command TEXT or BINARY.
 * @param compression Encoding.
 * @param completion Optional aggregate callback.
 * @return Immediate routing or queue status.
 */
std::error_code ServerGroup::Push(
    std::string_view   session,
    std::string_view   payload,
    Command            command,
    Compression        compression,
    const PushHandler& completion) {
    if (!session.empty() || workers_.size() == 1) {
        return workers_[GetSessionShard(session, workers_.size())]->Push(
            session, payload, command, compression, completion);
    }
    if (payload.size() > workers_[0]->server_options_.max_packet_bytes_) {
        return std::make_error_code(std::errc::message_size);
    }
    if (compression != Compression::NONE && compression != Compression::LZ4) {
        return std::make_error_code(std::errc::invalid_argument);
    }
    const auto                                charge = payload.size() + kHeaderSize;
    std::vector<PushRequest>                  requests;
    std::vector<std::unique_lock<std::mutex>> locks;
    bool                                      reserved = false;
    std::size_t                               appended = 0;
    std::error_code                           error;
    try {
        locks.reserve(workers_.size());
        for (const auto& worker : workers_) {
            locks.emplace_back(worker->mutex_);
            if (worker->GetState() == State::IDLE || worker->IsStopping()) {
                return std::make_error_code(std::errc::operation_canceled);
            }
            if (worker->pending_pushes_ >= worker->server_options_.max_push_requests_ ||
                charge > worker->server_options_.max_push_queue_bytes_ - worker->pending_bytes_) {
                return std::make_error_code(std::errc::no_buffer_space);
            }
        }
        // Charge each shard before compressing or copying a user callback. No user code runs
        // locked.
        for (const auto& worker : workers_) {
            ++worker->pending_pushes_;
            worker->pending_bytes_ += charge;
        }
        reserved = true;
        locks.clear();

        const auto frame = Encode(command, payload, compression);
        auto       group = completion ? std::make_shared<BroadcastCompletion>() : nullptr;
        if (group) {
            group->remaining_ = workers_.size();
            group->handler_   = completion;
        }
        requests.resize(workers_.size());
        for (auto& request : requests) {
            request.frame_  = frame;
            request.charge_ = charge;
            if (group) {
                request.completion_ = [group](const PushResult& result) { group->Add(result); };
            }
        }
        // Use the same order for reservation and publication. No partial broadcast is visible.
        for (const auto& worker : workers_) {
            locks.emplace_back(worker->mutex_);
            if (worker->IsStopping()) {
                error = std::make_error_code(std::errc::operation_canceled);
                break;
            }
        }
        if (!error) {
            for (; appended < workers_.size(); ++appended) {
                workers_[appended]->pushes_.push_back(std::move(requests[appended]));
            }
            for (const auto& worker : workers_) {
                worker->loop_.Wake();
            }
            return {};
        }
    } catch (const std::bad_alloc&) {
        error = std::make_error_code(std::errc::not_enough_memory);
    } catch (...) {
        error = std::make_error_code(std::errc::invalid_argument);
    }

    // Remove any staged requests before unlock. Retain their user callback until after unlock.
    while (appended != 0) {
        --appended;
        requests[appended] = std::move(workers_[appended]->pushes_.back());
        workers_[appended]->pushes_.pop_back();
    }
    locks.clear();
    if (reserved) {
        for (const auto& worker : workers_) {
            const std::lock_guard lock(worker->mutex_);
            --worker->pending_pushes_;
            worker->pending_bytes_ -= charge;
        }
    }
    return error;
}

/**
 * @brief Update the shared registry.
 * @param passphrase Token.
 * @param ttl Lifetime.
 * @return Registry status.
 */
std::error_code ServerGroup::SetPassphrase(
    std::string_view          passphrase,
    std::chrono::milliseconds ttl) {
    return workers_[0]->SetPassphrase(passphrase, ttl);
}

/**
 * @brief Revoke a shared token.
 * @param passphrase Token.
 * @return True when removed.
 */
bool ServerGroup::RemovePassphrase(std::string_view passphrase) noexcept {
    return workers_[0]->RemovePassphrase(passphrase);
}

}  // namespace XOS::Comet::Detail
