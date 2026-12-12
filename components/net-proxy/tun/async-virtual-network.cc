/**
 * @file async-virtual-network.cc
 * @brief Dispatches nonblocking packet attempts in response to native readiness.
 */

#include "async-virtual-network.h"

#include "packet-event-queue.h"

#include <algorithm>
#include <utility>

namespace XOS::NetProxy {
namespace {

/**
 * @brief Ask the device to try exactly the work available without waiting.
 */
constexpr Common::Deadline kNoWait(Common::Deadline::TimePoint::min());

}  // namespace

/**
 * @brief Check for a readiness backend without allocating an event queue.
 * @return True when readiness-driven packet dispatch is compiled in.
 */
bool AsyncVirtualNetwork::IsSupported() noexcept {
    return Detail::PacketEventQueue::IsSupported();
}

/**
 * @brief Create a network whose packet attempts use the descriptor-backed readiness path.
 * @param options Native interface configuration.
 * @return Owned asynchronous channel or the first setup error.
 */
Result<AsyncVirtualNetwork> AsyncVirtualNetwork::Open(const NetworkOptions& options) {
    auto settings = options;
    // The legacy ring submits and waits in one syscall. Async dispatch owns all waiting.
    settings.enable_native_batching_ = false;
    auto network                     = VirtualNetwork::Open(settings);
    return network ? Adopt(std::move(network).GetValue())
                   : Result<AsyncVirtualNetwork>::Failure(network.GetError());
}

/**
 * @brief Take ownership of a host descriptor and its native event watch.
 * @param descriptor Owned unframed descriptor.
 * @param name Name copied by the backend.
 * @return Owned asynchronous channel or the first setup error.
 */
Result<AsyncVirtualNetwork> AsyncVirtualNetwork::AdoptDescriptor(
    int              descriptor,
    std::string_view name) {
    /* A missing event backend must leave the descriptor available for synchronous adoption. */
    if (!IsSupported()) {
        return Result<AsyncVirtualNetwork>::Failure(
            std::make_error_code(std::errc::operation_not_supported));
    }
    auto network = VirtualNetwork::AdoptDescriptor(descriptor, name);
    return network ? Adopt(std::move(network).GetValue())
                   : Result<AsyncVirtualNetwork>::Failure(network.GetError());
}

/**
 * @brief Open the native queue before taking ownership of an event-capable packet device.
 * @param network Network moved only on success.
 * @return Asynchronous owner or a native or unsupported error.
 */
Result<AsyncVirtualNetwork> AsyncVirtualNetwork::Adopt(VirtualNetwork&& network) {
    using AsyncResult = Result<AsyncVirtualNetwork>;
    if (!network.device_) {
        return AsyncResult::Failure(std::make_error_code(std::errc::bad_file_descriptor));
    }
    const auto read  = network.device_->GetReadinessSource(false);
    const auto write = network.device_->GetReadinessSource(true);
    if (read == -1 || (write != -1 && write != read)) {
        return AsyncResult::Failure(std::make_error_code(std::errc::operation_not_supported));
    }
    auto queue = Detail::PacketEventQueue::Open(read);
    if (!queue) {
        return AsyncResult::Failure(queue.GetError());
    }
    return AsyncResult::Success(
        AsyncVirtualNetwork(std::move(network), std::move(queue).GetValue()));
}

/**
 * @brief Own the network and release the event queue before releasing the device.
 * @param network Owned packet endpoint.
 * @param queue Owned event queue.
 */
AsyncVirtualNetwork::AsyncVirtualNetwork(
    VirtualNetwork&&                            network,
    std::unique_ptr<Detail::PacketEventQueue>&& queue) noexcept
    : network_(std::move(network)), queue_(std::move(queue)) {
}

/**
 * @brief Transfer the queue, active operations and packet endpoint.
 * @param other Channel to move from.
 */
AsyncVirtualNetwork::AsyncVirtualNetwork(AsyncVirtualNetwork&& other) noexcept = default;

/**
 * @brief Abandon borrowed buffers and release native resources.
 */
AsyncVirtualNetwork::~AsyncVirtualNetwork() = default;

/**
 * @brief Save a receive request for the next dispatch.
 * @param slots Borrowed destinations.
 * @param deadline Monotonic operation deadline.
 * @return Success, invalid handle or busy.
 */
Result<void> AsyncVirtualNetwork::SubmitRead(
    std::span<PacketReadSlot> slots,
    Common::Deadline          deadline) noexcept {
    if (!queue_ || read_deadline_) {
        return Result<void>::Failure(std::make_error_code(
            queue_ ? std::errc::device_or_resource_busy : std::errc::bad_file_descriptor));
    }
    slots_          = slots;
    read_deadline_  = deadline;
    read_cancelled_ = false;
    return Result<void>::Success();
}

/**
 * @brief Save a send request for the next dispatch.
 * @param packets Borrowed outgoing views.
 * @param deadline Monotonic operation deadline.
 * @return Success, invalid handle or busy.
 */
Result<void> AsyncVirtualNetwork::SubmitWrite(
    std::span<const PacketView> packets,
    Common::Deadline            deadline) noexcept {
    if (!queue_ || write_deadline_) {
        return Result<void>::Failure(std::make_error_code(
            queue_ ? std::errc::device_or_resource_busy : std::errc::bad_file_descriptor));
    }
    packets_         = packets;
    write_deadline_  = deadline;
    write_cancelled_ = false;
    return Result<void>::Success();
}

/**
 * @brief Cancel the queued receive before the next packet attempt.
 */
void AsyncVirtualNetwork::CancelRead() noexcept {
    read_cancelled_ = read_deadline_.has_value();
}

/**
 * @brief Cancel the queued send before the next packet attempt.
 */
void AsyncVirtualNetwork::CancelWrite() noexcept {
    write_cancelled_ = write_deadline_.has_value();
}

/**
 * @brief Run nonblocking attempts and wait on readiness only while an operation needs it.
 * @param deadline Bound on the event-queue wait.
 * @return One or both completed operations, or an empty result on dispatch expiry.
 */
PacketCompletions AsyncVirtualNetwork::Dispatch(Common::Deadline deadline) noexcept {
    PacketCompletions completed;
    if (!queue_) {
        return completed;
    }
    std::error_code queueError;
    for (;;) {
        auto       nextWake = deadline.GetTimePoint();
        const auto now      = Common::Deadline::Clock::now();
        if (read_deadline_) {
            auto received =
                read_cancelled_ || queueError
                    ? Result<std::size_t>::Failure(
                          read_cancelled_ ? std::make_error_code(std::errc::operation_canceled)
                                          : queueError)
                    : network_.ReadPackets(slots_, kNoWait);
            if (received || received.GetError() != std::errc::timed_out ||
                read_deadline_->IsExpired(now)) {
                completed.read_.emplace(std::move(received));
                read_deadline_.reset();
                slots_ = {};
            } else {
                nextWake = std::min(nextWake, read_deadline_->GetTimePoint());
            }
        }
        if (write_deadline_) {
            auto written =
                write_cancelled_ || queueError
                    ? PacketWriteResult{0, write_cancelled_ ? std::make_error_code(std::errc::operation_canceled) : queueError}
                    : network_.WritePackets(packets_, kNoWait);
            if (written.packets_written_ == 0 && written.error_ == std::errc::timed_out &&
                network_.device_->GetReadinessSource(true) == -1) {
                // Wintun has no writable notification. Return backpressure to its caller.
                written.error_ = std::make_error_code(std::errc::no_buffer_space);
            }
            if (written.packets_written_ != 0 || written.error_ != std::errc::timed_out ||
                write_deadline_->IsExpired(now)) {
                completed.write_ = written;
                write_deadline_.reset();
                packets_ = {};
            } else {
                nextWake = std::min(nextWake, write_deadline_->GetTimePoint());
            }
        }
        if (completed.read_ || completed.write_ || deadline.IsExpired(now) ||
            (!read_deadline_ && !write_deadline_)) {
            return completed;
        }
        queueError = queue_->Wait(
            read_deadline_.has_value(), write_deadline_.has_value(), Common::Deadline(nextWake));
    }
}

/**
 * @brief Read successful packet counters from the shared validation layer.
 * @return Current packet and byte totals.
 */
TrafficStats AsyncVirtualNetwork::GetTrafficStats() const noexcept {
    return network_.GetTrafficStats();
}

}  // namespace XOS::NetProxy
