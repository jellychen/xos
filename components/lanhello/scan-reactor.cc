/**
 * @file scan-reactor.cc
 * @brief Multiplexes nonblocking mDNS publication, scans, deadlines and cancellation.
 */

#include "scan-reactor.h"
#include "browse-cache.h"
#include "dns-wire.h"
#include "io-wakeup.h"
#include "network-error.h"
#include "publication.h"
#include "transport.h"
#include "common/time/deadline.h"

#include <algorithm>
#include <condition_variable>
#include <list>
#include <mutex>
#include <new>
#include <set>
#include <thread>
#include <utility>

namespace XOS::LanHello::Detail {
namespace {

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

/**
 * @brief Timers for retransmits, network recovery and DNS-SD follow-up questions.
 */
constexpr auto kNetworkRefresh      = 2s;
constexpr auto kNetworkRetry        = 250ms;
constexpr auto kResolveInterval     = 150ms;
constexpr auto kAnnouncementRefresh = 60s;

/**
 * @brief Saturate a millisecond timeout before converting it to native clock ticks.
 * @param timeout Positive timeout in milliseconds.
 * @return Absolute steady-clock deadline.
 */
Clock::time_point ScanDeadline(std::chrono::milliseconds timeout) {
    const auto limit =
        std::chrono::duration_cast<std::chrono::milliseconds>(Clock::duration::max());
    return Common::Deadline::After(std::min(timeout, limit)).GetTimePoint();
}

/**
 * @brief Transmit one question on every joined link, accepting a working address family.
 * @param sockets Open multicast sockets.
 * @param question Encoded DNS question.
 * @return Empty status when at least one send succeeds.
 */
std::error_code Send(const std::vector<Transport>& sockets, std::string_view question) {
    std::error_code error;
    bool            sent = false;
    for (const auto& socket : sockets) {
        for (const auto& link : socket.Interfaces()) {
            if (const auto status = socket.Send(link, question)) {
                RecordNetworkFailure(error, status);
            } else {
                sent = true;
            }
        }
    }
    if (sent) {
        return {};
    }
    return error ? error : std::make_error_code(std::errc::network_unreachable);
}

}  // namespace

/**
 * @brief Owns one socket-readiness thread and one application completion sequence.
 * @details Scans share the transport but maintain independent results and deadlines. A callback
 *     may submit a scan or wait for a promise because promises complete on the I/O thread.
 */
class ScanReactor final {
public:

    /**
     * @brief Start the single I/O thread used by publications and scans.
     * @throws std::system_error If a required thread or notification channel cannot start.
     */
    ScanReactor() {
        io_ = std::thread([this] { Run(); });
    }

    /**
     * @brief Stop I/O, retire outstanding requests and drain accepted completions.
     */
    ~ScanReactor() {
        Stop();
        {
            std::lock_guard lock(completion_mutex_);
            dispatch_stopping_ = true;
        }
        completion_ready_.notify_one();
        if (callbacks_.joinable()) {
            callbacks_.join();
        }
    }

    /**
     * @brief Transfer a request to the I/O thread.
     * @param deadline End of the discovery window.
     * @param excludeId Local instance to omit.
     * @param cancel Copyable cancellation handle.
     * @param completion Moved after the queue node is allocated.
     * @param userCallback Whether to run the completion on the application callback thread.
     * @return Empty on acceptance or the current reactor shutdown error.
     */
    std::error_code Submit(
        Clock::time_point   deadline,
        std::string_view    excludeId,
        const Cancellation& cancel,
        ScanCallback&       completion,
        bool                userCallback) {
        cancel.Bind(wake_);
        {
            std::lock_guard lock(submission_mutex_);
            if (closed_) {
                return closed_;
            }
            // Promise-only and publication-only clients never need this thread.
            if (userCallback && !callbacks_.joinable()) {
                callbacks_ = std::thread([this] { Dispatch(); });
            }
            pending_.push_back(
                {deadline, std::string(excludeId), cancel, {}, userCallback, {}, {}});
            pending_.back().completion_ = std::move(completion);
        }
        wake_->Signal();
        return {};
    }

    /**
     * @brief Register an advertisement and wait for its initial send.
     * @param publication Shared device registration.
     * @return Error if startup was rejected, or zero when the publication is active.
     */
    std::error_code Register(const std::shared_ptr<Publication>& publication) {
        {
            std::lock_guard lock(submission_mutex_);
            if (closed_) {
                return closed_;
            }
            publication->wake_ = wake_;
            pending_publications_.push_back(publication);
        }
        wake_->Signal();
        return publication->WaitForStart();
    }

private:

    /**
     * @brief Owns one scan from enqueue through completion delivery.
     */
    struct Request {
        Clock::time_point deadline_;       // Time measured from submission, including queue delay.
        std::string       exclude_id_;     // Immutable identity to filter from this scan.
        Cancellation      cancellation_;   // Shared stop request.
        ScanCallback      completion_;     // Transferred exactly once at completion.
        bool              user_callback_;  // Selects the application callback sequence.
        BrowseCache       cache_;          // Responses observed during this scan only.
        ScanResult        result_;         // Saved when delivery crosses to the callback thread.
    };

    using Requests     = std::list<Request>;
    using Publications = std::list<std::shared_ptr<Publication>>;

    /**
     * @brief Reject further submissions and interrupt the kernel wait.
     */
    void Stop() {
        {
            std::lock_guard lock(submission_mutex_);
            if (!closed_) {
                closed_ = std::make_error_code(std::errc::operation_canceled);
            }
        }
        wake_->Signal();
        io_.join();
    }

    /**
     * @brief Transfer a finished node directly to its completion destination.
     * @param request Active request to remove.
     * @param result Owned scan result.
     */
    void Complete(Requests::iterator request, ScanResult result) {
        if (request->user_callback_) {
            request->result_ = std::move(result);
            request->cache_  = {};
            {
                std::lock_guard lock(completion_mutex_);
                completed_.splice(completed_.end(), active_, request);
            }
            completion_ready_.notify_one();
        } else {
            auto completion = std::move(request->completion_);
            active_.erase(request);
            DeliverScan(completion, std::move(result));
        }
    }

    /**
     * @brief Drain application callbacks outside the native I/O thread and queue locks.
     */
    void Dispatch() {
        Requests ready;
        for (;;) {
            {
                std::unique_lock lock(completion_mutex_);
                completion_ready_.wait(
                    lock, [&] { return dispatch_stopping_ || !completed_.empty(); });
                if (completed_.empty()) {
                    return;
                }
                ready.splice(ready.end(), completed_);
            }
            for (auto& request : ready) {
                DeliverScan(request.completion_, std::move(request.result_));
            }
            ready.clear();
        }
    }

    /**
     * @brief Finish canceled, expired or unsupported requests before receiving another packet.
     * @param now Time sampled on the I/O thread.
     * @param networkError Last unresolved transport failure.
     * @return Earliest deadline remaining in the active list.
     */
    Clock::time_point FinishDue(Clock::time_point now, std::error_code networkError) {
        auto       deadline    = Clock::time_point::max();
        const bool unsupported = networkError && networkError == std::errc::operation_not_supported;
        for (auto current = active_.begin(); current != active_.end();) {
            const auto request  = current++;
            const bool canceled = request->cancellation_.IsCanceled();
            if (!canceled && !unsupported && now < request->deadline_) {
                deadline = std::min(deadline, request->deadline_);
                continue;
            }
            ScanResult result;
            result.canceled_ = canceled;
            if (!canceled && networkError) {
                result.error_ = networkError;
            } else {
                try {
                    result.devices_ = request->cache_.Devices(now, request->exclude_id_);
                } catch (const std::bad_alloc&) {
                    result.error_ = std::make_error_code(std::errc::not_enough_memory);
                }
            }
            Complete(request, std::move(result));
        }
        return deadline;
    }

    /**
     * @brief Transfer newly accepted work and detect shutdown.
     * @param submitted Whether the queue contained any new requests.
     * @return Explicit closing reason, or zero while the loop should continue.
     */
    std::error_code TakePending(bool& submitted) {
        std::lock_guard lock(submission_mutex_);
        submitted = !pending_.empty();
        active_.splice(active_.end(), pending_);
        publications_.splice(publications_.end(), pending_publications_);
        return closed_;
    }

    /**
     * @brief Run startup, reply, refresh and withdrawal work for all advertisements.
     * @param sockets Shared transport, possibly empty during an outage.
     * @param now Time sampled on the I/O thread.
     * @param networkError Current outage error, if present.
     * @return Earliest remaining publication deadline.
     */
    Clock::time_point AdvancePublications(
        const std::vector<Transport>& sockets,
        Clock::time_point             now,
        std::error_code               networkError) {
        auto wakeAt = Clock::time_point::max();
        for (auto current = publications_.begin(); current != publications_.end();) {
            const auto position    = current++;
            auto&      publication = **position;
            if (publication.stopping_.load(std::memory_order_relaxed)) {
                if (publication.advertised_) {
                    static_cast<void>(publication.Send(sockets, true));
                }
                publication.Report({}, true);
                publications_.erase(position);
                continue;
            }
            const bool starting = !publication.announce_at_.has_value();
            if (starting || now >= std::min(*publication.announce_at_, publication.reply_at_)) {
                const auto error =
                    !sockets.empty()
                        ? publication.Send(sockets)
                        : (networkError ? networkError
                                        : std::make_error_code(std::errc::network_unreachable));
                if (starting && error &&
                    (!publication.retry_network_ || error == std::errc::not_enough_memory ||
                     error == std::errc::operation_not_supported)) {
                    publication.Report(error, true);
                    publications_.erase(position);
                    continue;
                }
                publication.advertised_ |= !error;
                publication.reply_at_ = Clock::time_point::max();
                if (sockets.empty()) {
                    publication.announce_at_ = Clock::time_point::max();
                } else {
                    const auto delay =
                        error ? kNetworkRefresh : (starting ? 1s : kAnnouncementRefresh);
                    publication.announce_at_ = now + delay;
                }
                publication.Report(error);
            }
            wakeAt = std::min({wakeAt, *publication.announce_at_, publication.reply_at_});
        }
        return wakeAt;
    }

    /**
     * @brief Schedule updates after transport recovery or a detected outage.
     * @param now Time for the next send or error report.
     */
    void RefreshPublications(Clock::time_point now) {
        for (const auto& publication : publications_) {
            if (publication->announce_at_) {
                publication->announce_at_ = now;
            }
        }
    }

    /**
     * @brief Withdraw previously sent records before closing or replacing sockets.
     * @param sockets Transport used for the current advertisements.
     */
    void WithdrawPublications(const std::vector<Transport>& sockets) {
        for (const auto& publication : publications_) {
            if (publication->advertised_) {
                static_cast<void>(publication->Send(sockets, true));
                publication->advertised_ = false;
            }
        }
    }

    /**
     * @brief Drive all outstanding scans through socket readiness and monotonic timers.
     * @return Error used to finish outstanding work if shutdown was requested.
     */
    std::error_code Loop() {
        const auto             query = MakeQuery();
        std::vector<Interface> interfaces;
        std::vector<Transport> sockets;
        auto                   refresh   = Clock::time_point::min();
        auto                   queryAt   = refresh;
        auto                   resolveAt = refresh;
        auto                   spacing   = 1s;
        std::error_code        networkError;
        const std::function<void(std::string_view, unsigned, std::string_view)> onPacket =
            [&](std::string_view wire, unsigned scope, std::string_view source) {
                const auto now = Clock::now();
                if (!active_.empty()) {
                    const auto records = ReadResponse(wire, scope);
                    if (!records.empty()) {
                        for (auto& request : active_) {
                            if (now < request.deadline_ && !request.cancellation_.IsCanceled()) {
                                request.cache_.AcceptRecords(records, scope, source, now);
                            }
                        }
                    }
                }
                if (!publications_.empty()) {
                    const auto questions = ReadPublicationQuestions(wire);
                    if (questions.browse_all_ || !questions.ids_.empty()) {
                        for (const auto& publication : publications_) {
                            if (publication->reply_at_ == Clock::time_point::max() &&
                                questions.Matches(publication->Id())) {
                                publication->reply_at_ = now + publication->jitter_;
                            }
                        }
                    }
                }
            };
        for (;;) {
            bool submitted;
            if (const auto closing = TakePending(submitted)) {
                WithdrawPublications(sockets);
                return closing;
            }
            const auto now      = Clock::now();
            auto       deadline = FinishDue(now, networkError);
            if (active_.empty() && publications_.empty()) {
                sockets.clear();
                interfaces.clear();
                networkError.clear();
                refresh = Clock::time_point::min();
                static_cast<void>(Transport::Receive(sockets, -1ms, onPacket, wake_.get()));
                continue;
            }
            if (submitted && !sockets.empty()) {
                // Coalesce submissions, while giving newly started scans a fresh question.
                queryAt = now;
                spacing = 1s;
            }

            try {
                if (now >= refresh) {
                    refresh = now + kNetworkRefresh;
                    if (auto updated = ReadInterfaceUpdate(!sockets.empty())) {
                        const bool changed = !SameInterfaces(interfaces, *updated);
                        if (changed) {
                            auto replacement = Transport::Open(*updated);
                            WithdrawPublications(sockets);
                            sockets    = std::move(replacement);
                            interfaces = std::move(*updated);
                            for (auto& request : active_) {
                                request.cache_ = {};
                            }
                        }
                        if (changed || Transport::Restore(sockets, interfaces)) {
                            queryAt   = Clock::now();
                            resolveAt = queryAt + kResolveInterval;
                            spacing   = 1s;
                            networkError.clear();
                            RefreshPublications(queryAt);
                        }
                    }
                }
                const auto ready         = Clock::now();
                const auto publicationAt = AdvancePublications(sockets, ready, networkError);
                if (active_.empty() && publications_.empty()) {
                    continue;
                }
                if (ready >= deadline) {
                    continue;
                }
                if (!active_.empty() && !sockets.empty() && ready >= queryAt) {
                    networkError = Send(sockets, query);
                    if (networkError) {
                        if (networkError == std::errc::operation_not_supported) {
                            /*
                             * A later scan can retry without inheriting this failed send.
                             */
                            static_cast<void>(FinishDue(ready, networkError));
                            networkError.clear();
                            continue;
                        }

                        // A failed browse send must not close sockets used by publications.
                        queryAt = ready + kNetworkRetry;
                    } else {
                        queryAt = ready + spacing;
                        spacing = std::min(spacing * 2, 60s);
                    }
                }
                if (!active_.empty() && !sockets.empty() && ready >= resolveAt) {
                    resolveAt = ready + kResolveInterval;
                    std::set<std::string, std::less<>> questions;
                    for (auto& request : active_) {
                        for (auto& question :
                             request.cache_.Questions(ready, request.exclude_id_)) {
                            questions.insert(std::move(question));
                        }
                    }
                    for (const auto& question : questions) {
                        static_cast<void>(Send(sockets, question));
                    }
                }
                auto wakeAt = std::min({deadline, refresh, publicationAt});
                if (!active_.empty() && !sockets.empty()) {
                    wakeAt = std::min({wakeAt, queryAt, resolveAt});
                }
                const auto delay =
                    std::chrono::ceil<std::chrono::milliseconds>(wakeAt - Clock::now());
                if (const auto failure =
                        Transport::Receive(sockets, std::max(0ms, delay), onPacket, wake_.get())) {
                    refresh = std::min(refresh, Clock::now() + kNetworkRetry);
                    if (sockets.empty()) {
                        // Results remain usable while another address family is still receiving.
                        networkError = failure;
                        RefreshPublications(Clock::now());
                    }
                }
            } catch (const std::system_error& failure) {
                networkError = failure.code();
                sockets.clear();
                const auto failedAt = Clock::now();
                refresh = failedAt + (active_.empty() ? kNetworkRefresh : kNetworkRetry);
                RefreshPublications(failedAt);
            }
        }
    }

    /**
     * @brief Close the service on unexpected failure and complete each accepted request.
     */
    void Run() {
        std::error_code reason;
        try {
            reason = Loop();
        } catch (const std::bad_alloc&) {
            reason = std::make_error_code(std::errc::not_enough_memory);
        } catch (const std::system_error& failure) {
            reason = failure.code();
        } catch (...) {
            reason = std::make_error_code(std::errc::io_error);
        }
        {
            std::lock_guard lock(submission_mutex_);
            closed_ = reason;
            active_.splice(active_.end(), pending_);
            publications_.splice(publications_.end(), pending_publications_);
        }
        for (const auto& publication : publications_) {
            publication->Report(reason, true);
        }
        publications_.clear();
        while (!active_.empty()) {
            Complete(active_.begin(), {{}, reason});
        }
    }

    /**
     * @brief Native notification channel shared with attached cancellation handles.
     */
    const std::shared_ptr<IoWakeup> wake_ = std::make_shared<IoWakeup>();

    /**
     * @brief Submission lock, requests waiting to be accepted by I/O, and shutdown status.
     */
    std::mutex      submission_mutex_;
    Requests        pending_;
    Publications    pending_publications_;
    std::error_code closed_;

    /**
     * @brief Requests advanced exclusively by the native I/O thread.
     */
    Requests     active_;
    Publications publications_;

    /**
     * @brief Completion lock and condition for callbacks ready to run or finish on shutdown.
     */
    std::mutex              completion_mutex_;
    std::condition_variable completion_ready_;
    Requests                completed_;
    bool                    dispatch_stopping_ = false;

    /**
     * @brief Shared I/O thread and separate application callback thread.
     */
    std::thread io_;
    std::thread callbacks_;
};

namespace {

/**
 * @brief Access the one native multicast service for this process.
 * @return Shared publication and scan reactor.
 */
ScanReactor& GetReactor() {
    static ScanReactor reactor;
    return reactor;
}

}  // namespace

/**
 * @brief Submit an advertisement to the shared native service.
 * @param publication Device registration held by the advertiser.
 * @return Initial publication status.
 */
std::error_code StartNativePublication(const std::shared_ptr<Publication>& publication) {
    return GetReactor().Register(publication);
}

/**
 * @brief Accept native work or report initialization and queue failures through the same result.
 * @param timeout Positive scan duration.
 * @param excludeId Local advertisement to filter.
 * @param cancel Shared cancellation handle.
 * @param completion Completion moved on successful enqueue.
 * @param userCallback Whether application code needs the completion sequence.
 */
void SubmitNativeScan(
    std::chrono::milliseconds timeout,
    std::string_view          excludeId,
    const Cancellation&       cancel,
    ScanCallback&             completion,
    bool                      userCallback) {
    const auto      deadline = ScanDeadline(timeout);
    std::error_code error;
    try {
        error = GetReactor().Submit(deadline, excludeId, cancel, completion, userCallback);
    } catch (const std::system_error& failure) {
        error = failure.code();
    } catch (const std::bad_alloc&) {
        error = std::make_error_code(std::errc::not_enough_memory);
    }
    if (error) {
        DeliverScan(completion, {{}, error});
    }
}

}  // namespace XOS::LanHello::Detail
