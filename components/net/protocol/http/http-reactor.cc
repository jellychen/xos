/**
 * @file http-reactor.cc
 * @brief Schedules independent HTTP clients on shared libcurl Multi workers.
 */

#include "http-reactor.h"
#include "../../core/callback-pool.h"

#include <algorithm>
#include <array>
#include <atomic>

namespace Net::Detail {

/**
 * @brief Start one HTTP worker and bound its reusable idle connection cache.
 */
HttpReactor::HttpReactor() {
    multi_.reset(curl_multi_init());
    if (!multi_) {
        CheckCurl(CURLE_FAILED_INIT);
    }

    // Bound reusable idle sockets independently of the number of active transfers.
    CheckMulti(curl_multi_setopt(multi_.get(), CURLMOPT_MAXCONNECTS, 64L));
    CheckMulti(curl_multi_setopt(multi_.get(), CURLMOPT_MAX_TOTAL_CONNECTIONS, 2048L));
    worker_ = std::thread(&HttpReactor::Run, this);
}

/**
 * @brief Stop the worker and join it before releasing its Multi handle.
 */
HttpReactor::~HttpReactor() {
    {
        std::lock_guard lock(mutex_);
        stopping_ = true;
    }
    curl_multi_wakeup(multi_.get());
    worker_.join();
}

/**
 * @brief Select a worker from the shared reactor pool.
 * @return Shared worker assigned to the new client or connection.
 */
HttpReactor& HttpReactor::Select(bool downloadWorker) {
    RequireAsyncDns();
    CallbackPool::Http();
    if (downloadWorker) {
        // Filesystem writes and syncs must not hold up the regular HTTP workers.
        static std::array<HttpReactor, 2> downloads;
        static std::atomic<std::size_t> nextDownload = 0;
        return downloads[nextDownload.fetch_add(1, std::memory_order_relaxed) % downloads.size()];
    }
    static std::array<HttpReactor, 4> workers;
    static std::atomic<std::size_t>   next = 0;
    return workers[next.fetch_add(1, std::memory_order_relaxed) % workers.size()];
}

/**
 * @brief Schedule one client's pending work on this worker.
 * @param client Owning reference to the HTTP session.
 */
void HttpReactor::Notify(std::shared_ptr<Client::Impl> client) {
    bool inserted;
    {
        std::lock_guard lock(mutex_);
        if (failure_) {
            std::rethrow_exception(failure_);
        }
        if (stopping_) {
            throw Error(ErrorKind::CANCELLED, "HTTP worker stopped");
        }
        inserted = inbox_.insert(std::move(client)).second;
    }
    if (inserted) {
        curl_multi_wakeup(multi_.get());
    }
}

/**
 * @brief Wake the poller to process cancellation requests on the I/O thread.
 */
void HttpReactor::NotifyCancellation() noexcept {
    if (!cancellation_pending_.exchange(true, std::memory_order_acq_rel)) {
        curl_multi_wakeup(multi_.get());
    }
}

/**
 * @brief Attach a configured easy transfer to this reactor.
 * @param client Owning reference to the HTTP session.
 * @param transfer Transfer state being attached or finalized.
 * @throws Error If the request was cancelled or libcurl rejects the attachment.
 */
void HttpReactor::Start(std::shared_ptr<Client::Impl> client, std::unique_ptr<Transfer>& transfer) {
    if (transfer->StopRequested()) {
        std::rethrow_exception(HttpCancellation());
    }
    auto*      handle = transfer->Handle();
    auto       entry  = active_.try_emplace(handle).first;
    const auto code   = curl_multi_add_handle(multi_.get(), handle);
    if (code != CURLM_OK) {
        active_.erase(entry);
        CheckMulti(code);
    }
    entry->second = {std::move(client), std::move(transfer)};
}

/**
 * @brief Poll or dispatch the work owned by this worker.
 */
void HttpReactor::Run() noexcept {
    using Clock = std::chrono::steady_clock;
    try {
        ConfigureWorkerSignals();
        for (;;) {
            // Read cancellation before taking the inbox so newly notified clients are visible.
            const bool checkCancellation =
                cancellation_pending_.exchange(false, std::memory_order_acq_rel);
            {
                std::lock_guard lock(mutex_);
                if (stopping_) {
                    break;
                }
                runnable_.merge(inbox_);
                inbox_.clear();
            }
            if (checkCancellation) {
                CancelTransfers();
            }
            auto wakeAt = Clock::now() + std::chrono::seconds(1);
            std::erase_if(runnable_, [&](const auto& client) {
                // Check cancellation and deadlines at admission and for work still waiting.
                client->StartReadyWork(*this);
                return !client->Pending(wakeAt, checkCancellation);
            });

            int running = 0;
            CheckMulti(curl_multi_perform(multi_.get(), &running));
            if (FinishTransfers()) {
                continue;
            }
            const auto remaining =
                std::chrono::ceil<std::chrono::milliseconds>(wakeAt - Clock::now());
            CheckMulti(curl_multi_poll(
                multi_.get(),
                nullptr,
                0,
                static_cast<int>(std::max(remaining.count(), decltype(remaining.count()){0})),
                nullptr));
        }
        FailAll(std::make_exception_ptr(Error(ErrorKind::CANCELLED, "HTTP worker stopped")));
    } catch (...) {
        FailAll(std::current_exception());
    }
}

/**
 * @brief Remove active easy handles whose requests were cancelled.
 */
void HttpReactor::CancelTransfers() {
    for (auto next = active_.begin(); next != active_.end();) {
        const auto  current  = next++;
        const auto& transfer = current->second.second;
        if (transfer->StopRequested()) {
            FinishTransfer(current->first, CURLE_ABORTED_BY_CALLBACK);
        }
    }
}

/**
 * @brief Remove completed easy handles and resolve their operations.
 * @return True if at least one transfer completed during the poll.
 */
bool HttpReactor::FinishTransfers() {
    bool completed = false;
    int  messages  = 0;
    while (auto* message = curl_multi_info_read(multi_.get(), &messages)) {
        if (message->msg != CURLMSG_DONE) {
            continue;
        }
        FinishTransfer(message->easy_handle, message->data.result);
        completed = true;
    }
    return completed;
}

/**
 * @brief Detach a transfer and settle its result and client accounting.
 * @param handle Easy handle attached to this reactor.
 * @param result Transfer status or abort status supplied by the reactor.
 */
void HttpReactor::FinishTransfer(CURL* handle, CURLcode result) {
    CheckMulti(curl_multi_remove_handle(multi_.get(), handle));
    const auto entry = active_.find(handle);
    if (entry == active_.end()) {
        throw Error(ErrorKind::TRANSPORT, "HTTP reactor received an unknown transfer");
    }
    std::exception_ptr failure;
    try {
        if (entry->second.second->FollowRedirect(result)) {
            CheckMulti(curl_multi_add_handle(multi_.get(), handle));
            return;
        }
    } catch (...) {
        failure = std::current_exception();
    }
    auto finished            = active_.extract(entry);
    auto& [client, transfer] = finished.mapped();
    client->CompleteTransfer(*transfer, result, std::move(failure));
    runnable_.insert(client);
}

/**
 * @brief Fail the active and pending work after the poller becomes unusable.
 * @param failure Exception to propagate to the affected caller or handlers.
 */
void HttpReactor::FailAll(std::exception_ptr failure) {
    ClientSet inbox;
    {
        std::lock_guard lock(mutex_);
        failure_ = failure;
        inbox.swap(inbox_);
    }
    for (auto& [handle, active] : active_) {
        curl_multi_remove_handle(multi_.get(), handle);
        active.second->Fail(failure);
        --active.first->active_;
        active.first->CompleteWork();
        active.first->FailPending(failure);
    }
    active_.clear();
    for (const auto& client : inbox) {
        client->FailPending(failure);
    }
    for (const auto& client : runnable_) {
        client->FailPending(failure);
    }
    runnable_.clear();
}

}  // namespace Net::Detail
