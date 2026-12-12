/**
 * @file reactor.cc
 * @brief Polls nonblocking WebSocket connections on shared I/O workers.
 */

#include "reactor.h"
#include "core/callback-pool.h"
#include "event-loop.h"

#include <algorithm>
#include <array>
#include <atomic>

namespace Net::Detail {

/**
 * @brief Start one shared WebSocket I/O worker.
 */
WebSocketReactor::WebSocketReactor() : multi_(curl_multi_init(), curl_multi_cleanup) {
    if (!multi_) {
        CheckCurl(CURLE_FAILED_INIT);
    }
    worker_ = std::thread(&WebSocketReactor::Run, this);
}

/**
 * @brief Wake and join the reactor before releasing its Multi handle.
 */
WebSocketReactor::~WebSocketReactor() {
    {
        std::lock_guard lock(mutex_);
        stopping_ = true;
    }
    Wake();
    worker_.join();
}

/**
 * @brief Select a worker from the shared reactor pool.
 * @return Shared worker assigned to the new client or connection.
 */
WebSocketReactor& WebSocketReactor::Select() {
    /*
     * Session setup checks the resolver and scheme on the reactor so unsupported
     * configurations complete through the same future and event paths as other failures.
     */
    InitializeCurl();

    // The callback pool outlives the socket workers that post events to it.
    CallbackPool::WebSocket();
    static std::array<WebSocketReactor, 4> reactors;
    static std::atomic<std::size_t>        next = 0;
    return reactors[next.fetch_add(1, std::memory_order_relaxed) % reactors.size()];
}

/**
 * @brief Schedule a connection upgrade on this reactor.
 * @param connection Owning reference to the asynchronous WebSocket connection.
 */
void WebSocketReactor::Add(std::shared_ptr<WebSocketEventLoop> connection) {
    {
        std::lock_guard lock(mutex_);
        if (failure_) {
            std::rethrow_exception(failure_);
        }
        if (stopping_) {
            throw Error(ErrorKind::CANCELLED, "WebSocket worker stopped");
        }
        pending_.push_back(std::move(connection));
    }
    Wake();
}

/**
 * @brief Interrupt the reactor's poll when work changes.
 */
void WebSocketReactor::Wake() noexcept {
    curl_multi_wakeup(multi_.get());
}

/**
 * @brief Poll or dispatch the work owned by this worker.
 */
void WebSocketReactor::Run() noexcept {
    using Clock = std::chrono::steady_clock;
    try {
        ConfigureWorkerSignals();
        for (;;) {
            {
                std::lock_guard lock(mutex_);
                if (stopping_) {
                    break;
                }
            }
            StartPending();
            int running = 0;
            CheckMulti(curl_multi_perform(multi_.get(), &running));
            CompleteUpgrades();

            auto wakeAt = Clock::now() + std::chrono::seconds(1);
            sockets_.clear();
            owners_.clear();
            sockets_.reserve(connections_.size());
            owners_.reserve(connections_.size());
            for (auto it = connections_.begin(); it != connections_.end();) {
                auto& connection = **it;
                auto* upgrade    = connection.UpgradeHandle();
                try {
                    if (auto socket = connection.Step(wakeAt)) {
                        sockets_.push_back(*socket);
                        owners_.push_back(&connection);
                    }
                } catch (...) {
                    connection.Finish(std::current_exception());
                }
                if (connection.finished_.load()) {
                    upgrades_.erase(upgrade);
                    it = connections_.erase(it);
                } else {
                    ++it;
                }
            }
            const auto remaining =
                std::chrono::ceil<std::chrono::milliseconds>(wakeAt - Clock::now());
            const int timeout = remaining.count() > 0 ? static_cast<int>(remaining.count()) : 0;
            CheckMulti(curl_multi_poll(
                multi_.get(),
                sockets_.data(),
                static_cast<unsigned int>(sockets_.size()),
                timeout,
                nullptr));
            for (std::size_t i = 0; i < sockets_.size(); ++i) {
                owners_[i]->Ready(sockets_[i].revents);
            }
        }
        FailAll(std::make_exception_ptr(Error(ErrorKind::TRANSPORT, "WebSocket worker stopped")));
    } catch (...) {
        FailAll(std::current_exception());
    }
}

/**
 * @brief Register queued WebSocket upgrades with libcurl.
 */
void WebSocketReactor::StartPending() {
    std::vector<std::shared_ptr<WebSocketEventLoop>> pending;
    {
        std::lock_guard lock(mutex_);
        pending.swap(pending_);
    }
    for (auto& connection : pending) {
        try {
            connections_.push_back(connection);
            if (auto* handle = connection->Begin(multi_)) {
                upgrades_.emplace(handle, connection.get());
            }
        } catch (...) {
            connection->Finish(std::current_exception());
        }
    }
}

/**
 * @brief Deliver the finished upgrade results to their connections.
 */
void WebSocketReactor::CompleteUpgrades() {
    int messages = 0;
    while (auto* message = curl_multi_info_read(multi_.get(), &messages)) {
        if (message->msg != CURLMSG_DONE) {
            continue;
        }
        auto entry = upgrades_.extract(message->easy_handle);
        if (!entry.empty()) {
            auto& connection = *entry.mapped();
            try {
                connection.Upgraded(message->data.result);
            } catch (...) {
                connection.Finish(std::current_exception());
            }
        }
    }
}

/**
 * @brief Fail the active and pending work after the poller becomes unusable.
 * @param failure Exception to propagate to the affected caller or handlers.
 */
void WebSocketReactor::FailAll(std::exception_ptr failure) {
    std::vector<std::shared_ptr<WebSocketEventLoop>> pending;
    {
        std::lock_guard lock(mutex_);
        failure_ = failure;
        pending.swap(pending_);
    }
    upgrades_.clear();
    for (const auto& connection : connections_) {
        connection->Finish(failure);
    }
    connections_.clear();
    for (const auto& connection : pending) {
        connection->Finish(failure);
    }
}

}  // namespace Net::Detail
