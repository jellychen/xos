/**
 * @file icmp-tracer.cc
 * @brief Adapts the legacy trace API to the link-probe diagnostic library.
 */

#include "icmp-tracer.h"

#if defined(XOS_ICMP_TRACER_LINK_PROBE)
#include <link-probe/link-probe.h>

#include <new>
#include <string>
#include <thread>
#endif

#include <utility>

namespace XOS::NetIcmpTracer {

#if defined(XOS_ICMP_TRACER_LINK_PROBE)
namespace {

/**
 * @brief Convert a diagnostic completion status to its legacy counterpart.
 * @param status Completion status from link-probe.
 * @return Equivalent legacy trace status.
 */
TraceStatus ConvertStatus(LinkProbe::Status status) noexcept {
    switch (status) {
    case LinkProbe::Status::REACHED:           return TraceStatus::REACHED;
    case LinkProbe::Status::MAX_HOPS:          return TraceStatus::MAX_HOPS;
    case LinkProbe::Status::UNREACHABLE:       return TraceStatus::UNREACHABLE;
    case LinkProbe::Status::UNSUPPORTED:       return TraceStatus::UNSUPPORTED;
    case LinkProbe::Status::INVALID_ARGUMENT:  return TraceStatus::INVALID_ARGUMENT;
    case LinkProbe::Status::RESOLUTION_FAILED: return TraceStatus::RESOLUTION_FAILED;
    case LinkProbe::Status::PERMISSION_DENIED: return TraceStatus::PERMISSION_DENIED;
    default:                                   return TraceStatus::SYSTEM_ERROR;
    }
}

/**
 * @brief Convert a completed ICMP probe to its legacy hop classification.
 * @param status Status of the completed ICMP probe.
 * @return Equivalent legacy hop status.
 */
HopStatus ConvertHop(LinkProbe::Status status) noexcept {
    switch (status) {
    case LinkProbe::Status::REACHED:     return HopStatus::ECHO_REPLY;
    case LinkProbe::Status::HOP_LIMIT:   return HopStatus::TIME_EXCEEDED;
    case LinkProbe::Status::UNREACHABLE: return HopStatus::UNREACHABLE;
    default:                             return HopStatus::TIMEOUT;
    }
}

}  // namespace
#endif

/**
 * @brief Execute one ICMP probe per hop through the shared diagnostic backend.
 * @param destination Hostname or IP address borrowed until the call returns.
 * @param options Borrowed limits and address family for the trace.
 * @return Discovered hops and the reason the trace ended.
 * @throws std::bad_alloc If a result or socket address cannot be allocated.
 */
TraceResult Trace(std::string_view destination, const TraceOptions& options) {
    // Validate the same inputs when the legacy stub is built without link-probe.
    if (destination.empty() || destination.find('\0') != std::string_view::npos ||
        options.max_hops_ < 1 || options.max_hops_ > 255 || options.timeout_.count() < 1 ||
        options.timeout_.count() > 60000 ||
        (options.family_ != AddressFamily::ANY && options.family_ != AddressFamily::IPV4 &&
         options.family_ != AddressFamily::IPV6)) {
        return {.status_ = TraceStatus::INVALID_ARGUMENT};
    }

#if defined(XOS_ICMP_TRACER_LINK_PROBE)
    // The legacy interface exposes one sample per hop and no cancellation.
    const auto family = options.family_ == AddressFamily::IPV4   ? LinkProbe::AddressFamily::IPV4
                        : options.family_ == AddressFamily::IPV6 ? LinkProbe::AddressFamily::IPV6
                                                                 : LinkProbe::AddressFamily::ANY;
    auto       trace  = LinkProbe::Run(
        destination,
        {.mode_     = LinkProbe::Mode::TRACE,
                .family_   = family,
                .count_    = 1,
                .max_hops_ = options.max_hops_,
                .timeout_  = options.timeout_});
    TraceResult result{
        .status_       = ConvertStatus(trace.status_),
        .destination_  = std::move(trace.destination_),
        .native_error_ = trace.native_error_};
    result.hops_.reserve(trace.hops_.size());
    for (auto& hop : trace.hops_) {
        auto& sample = hop.samples_.front();
        result.hops_.push_back(
            {.hop_limit_       = hop.hop_limit_,
             .status_          = ConvertHop(sample.status_),
             .address_         = std::move(sample.address_),
             .round_trip_time_ = sample.rtt_.value_or(std::chrono::microseconds{})});
    }
    return result;
#else
    return {};
#endif
}

/**
 * @brief Run the legacy trace using its callback delivery contract.
 * @param destination Hostname or address copied for the worker.
 * @param completion Owned completion callback.
 * @param options Probe options copied for the worker.
 * @return True if the callback was accepted. False if it is empty.
 * @throws std::system_error If the worker cannot be started.
 * @throws std::bad_alloc If the input cannot be copied.
 */
bool TraceAsync(
    std::string_view    destination,
    TraceCompletion     completion,
    const TraceOptions& options) {
    if (!completion) {
        return false;
    }

#if defined(XOS_ICMP_TRACER_LINK_PROBE)
    // A build without a native backend preserves the legacy inline completion.
    if (!LinkProbe::IsSupported()) {
        completion(Trace(destination, options));
        return true;
    }

    // Preserve the legacy callback API while routing the actual probes through Trace.
    std::thread([target = std::string(destination), options, completion = std::move(completion)] {
        TraceResult result;
        try {
            result = Trace(target, options);
        } catch (const std::bad_alloc&) {
            result.status_ = TraceStatus::SYSTEM_ERROR;
        }
        completion(std::move(result));
    }).detach();
#else
    completion(Trace(destination, options));
#endif
    return true;
}

}  // namespace XOS::NetIcmpTracer
