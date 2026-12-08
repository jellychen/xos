/**
 * @file client.h
 * @brief Checks whether an IP address or HTTP(S) endpoint is reachable.
 */

#ifndef NXR_NET_PROTOCOL_PING_CLIENT_H
#define NXR_NET_PROTOCOL_PING_CLIENT_H

#include "core/async-callback.h"
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <future>
#include <initializer_list>
#include <memory>
#include <span>
#include <string_view>
#include <vector>

namespace Net {
namespace Detail {
class PendingPing;
}

/**
 * @brief Outcome of checking one destination.
 */
enum class PingStatus {
    /**
     * @brief The target replied to ICMP or sent an HTTP response.
     */
    REACHABLE,

    /**
     * @brief The connection or route to the target failed.
     */
    UNREACHABLE,

    /**
     * @brief No result arrived before the probe deadline.
     */
    TIMEOUT,

    /**
     * @brief The owning client closed before the operation completed.
     */
    CANCELLED,

    /**
     * @brief The target or timeout could not describe a valid probe.
     */
    INVALID_TARGET,

    /**
     * @brief The local protocol or required permission is unavailable.
     */
    UNAVAILABLE,

    /**
     * @brief The existing scheduler had no capacity to accept the probe.
     */
    BUSY,
};

/**
 * @brief Reachability and timing for one destination.
 */
struct PingResult {
    /**
     * @brief Final outcome, defaulting to no available probe.
     */
    PingStatus status_ = PingStatus::UNAVAILABLE;

    /**
     * @brief Elapsed time from submission to publication of the result.
     */
    std::chrono::microseconds elapsed_{};

    /**
     * @brief HTTP response status, or zero when no HTTP response was received.
     */
    long http_status_ = 0;

    /**
     * @brief Check whether this probe received a reply.
     * @return True for a reply from the target, including non-2xx HTTP responses.
     */
    [[nodiscard]] bool IsReachable() const noexcept {
        return status_ == PingStatus::REACHABLE;
    }
};

/**
 * @brief Receives one ping result on the existing Net callback dispatcher.
 */
using PingCallback = std::function<void(PingResult)>;

/**
 * @brief Receives each completed probe with its zero-based index in the submitted batch.
 */
using PingBatchCallback = std::function<void(std::size_t, PingResult)>;

/**
 * @brief Reusable connectivity client sharing the existing HTTP and ICMP schedulers.
 * @details Numeric IPv4 and IPv6 destinations use one ICMP Echo. HTTP(S) URLs use HEAD
 * without following redirects. Concurrent submissions and Close are supported. Destruction
 * must be synchronized with calls into the client. Already scheduled callbacks may outlive it.
 */
class PingClient final {
public:

    /**
     * @brief Store the configuration for repeated connectivity checks.
     * @param caFile Optional PEM CA bundle. An empty path uses system trust.
     * @throws std::filesystem::filesystem_error If a relative CA path cannot be resolved.
     * @throws std::bad_alloc If client state cannot be allocated.
     */
    explicit PingClient(const std::filesystem::path& caFile = {});

    /**
     * @brief Cancel remaining probes and release the session.
     */
    ~PingClient();

    /**
     * @brief Disallow sharing ownership by copying a client.
     * @param other Client that would be copied.
     */
    PingClient(const PingClient& other) = delete;

    /**
     * @brief Disallow replacing a client by copy.
     * @param other Client that would be copied.
     * @return This client.
     */
    PingClient& operator=(const PingClient& other) = delete;

    /**
     * @brief Submit one probe and wait for its result.
     * @param target Borrowed IPv4 or IPv6 literal or absolute HTTP(S) URL.
     * @param timeout Deadline from submission, from 1 ms through 60 seconds.
     * @return Reachability, elapsed time, and the HTTP status when available.
     * @throws std::exception If the scheduler or the result cannot be created.
     */
    [[nodiscard]] PingResult Ping(
        std::string_view          target,
        std::chrono::milliseconds timeout = std::chrono::milliseconds{1500});

    /**
     * @brief Submit one probe and return its independently readable result.
     * @param target Borrowed destination, copied as needed during submission.
     * @param timeout Deadline from submission, from 1 ms through 60 seconds.
     * @return Future that releases without waiting for the probe.
     * @throws std::bad_alloc If the result state cannot be allocated.
     */
    [[nodiscard]] std::future<PingResult> PingAsync(
        std::string_view          target,
        std::chrono::milliseconds timeout = std::chrono::milliseconds{1500});

    /**
     * @brief Submit one probe and dispatch its result on the existing callback workers.
     * @param target Borrowed destination, copied as needed during submission.
     * @param callback Owned handler, including for timeout and cancellation outcomes.
     * @param timeout Deadline from submission, from 1 ms through 60 seconds.
     * @return Future for callback completion or a probe, dispatch, or callback exception.
     * @throws std::invalid_argument If the callback is empty.
     * @throws std::bad_alloc If the dispatch state cannot be allocated.
     * @throws Error If the Ping callback admission limit is reached.
     */
    std::future<void> PingAsync(
        std::string_view          target,
        PingCallback              callback,
        std::chrono::milliseconds timeout = std::chrono::milliseconds{1500});

    /**
     * @brief Submit all probes before waiting for their results.
     * @param targets Borrowed destinations in the requested result order.
     * @param timeout Deadline for each probe, from 1 ms through 60 seconds.
     * @return Completed results in input order.
     * @throws std::exception If submission or a probe fails with an exception.
     */
    [[nodiscard]] std::vector<PingResult> PingAll(
        std::span<const std::string_view> targets,
        std::chrono::milliseconds         timeout = std::chrono::milliseconds{1500});

    /**
     * @brief Submit a batch without waiting for any probe.
     * @param targets Borrowed destinations, copied as needed during submission.
     * @param timeout Deadline for each probe, from 1 ms through 60 seconds.
     * @return Independent result futures in input order.
     * @throws std::bad_alloc If result storage cannot be allocated.
     */
    [[nodiscard]] std::vector<std::future<PingResult>> PingAllAsync(
        std::span<const std::string_view> targets,
        std::chrono::milliseconds         timeout = std::chrono::milliseconds{1500});

    /**
     * @brief Submit a batch and deliver each completed probe as it becomes ready.
     * @param targets Borrowed destinations, copied as needed during submission.
     * @param callback Owned handler receiving each input index and result on the dispatcher.
     * @param timeout Deadline for each probe, from 1 ms through 60 seconds.
     * @return Dispatch completion futures in input order. Callbacks run serially as probes finish.
     * @throws std::invalid_argument If the callback is empty.
     * @throws std::bad_alloc If dispatch state cannot be allocated.
     * @throws Error If the full batch cannot be admitted.
     */
    std::vector<std::future<void>> PingAllAsync(
        std::span<const std::string_view> targets,
        PingBatchCallback                 callback,
        std::chrono::milliseconds         timeout = std::chrono::milliseconds{1500});

    /**
     * @brief Check a list of destinations concurrently and wait for completion.
     * @param targets Destination list borrowed during submission.
     * @param timeout Deadline for each probe, from 1 ms through 60 seconds.
     * @return Completed results in input order.
     * @throws std::exception If submission or a probe fails with an exception.
     */
    [[nodiscard]] std::vector<PingResult> PingAll(
        std::initializer_list<std::string_view> targets,
        std::chrono::milliseconds               timeout = std::chrono::milliseconds{1500}) {
        return PingAll(std::span(targets.begin(), targets.size()), timeout);
    }

    /**
     * @brief Check a list of destinations without waiting for completion.
     * @param targets Destination list borrowed during submission.
     * @param timeout Deadline for each probe, from 1 ms through 60 seconds.
     * @return Independent result futures in input order.
     * @throws std::bad_alloc If result storage cannot be allocated.
     */
    [[nodiscard]] std::vector<std::future<PingResult>> PingAllAsync(
        std::initializer_list<std::string_view> targets,
        std::chrono::milliseconds               timeout = std::chrono::milliseconds{1500}) {
        return PingAllAsync(std::span(targets.begin(), targets.size()), timeout);
    }

    /**
     * @brief Check a list of destinations and notify the handler as each probe completes.
     * @param targets Destination list borrowed during submission.
     * @param callback Owned handler receiving each input index and result.
     * @param timeout Deadline for each probe, from 1 ms through 60 seconds.
     * @return Dispatch completion futures in input order.
     * @throws std::invalid_argument If the callback is empty.
     * @throws std::bad_alloc If dispatch state cannot be allocated.
     * @throws Error If the full batch cannot be admitted.
     */
    std::vector<std::future<void>> PingAllAsync(
        std::initializer_list<std::string_view> targets,
        PingBatchCallback                       callback,
        std::chrono::milliseconds               timeout = std::chrono::milliseconds{1500});

    /**
     * @brief Permanently close the client and publish cancellation for unfinished probes.
     */
    void Close() noexcept;

    /**
     * @brief Dispatch the probe status or an infrastructure exception.
     * @param target Borrowed numeric IP address or HTTP(S) URL.
     * @param callback Owned result handler.
     * @param timeout Per-probe deadline.
     * @return Future for callback dispatch.
     */
    std::future<void> PingWithCallback(
        std::string_view target, AsyncCallback<PingResult> callback,
        std::chrono::milliseconds timeout = std::chrono::milliseconds{1500});

private:

    class Impl;

    /**
     * @brief Choose and start the appropriate transport for one probe.
     * @param target Borrowed destination, copied if the backend needs it after submission.
     * @param timeout Per-probe deadline measured from creation of the result state.
     * @param pending Completion state retained by the backend until it settles.
     */
    void Submit(
        std::string_view                            target,
        std::chrono::milliseconds                   timeout,
        const std::shared_ptr<Detail::PendingPing>& pending);

    /**
     * @brief Session and cancellation source owned by this client.
     */
    std::unique_ptr<Impl> impl_;
};

}  // namespace Net

#endif  // NXR_NET_PROTOCOL_PING_CLIENT_H
