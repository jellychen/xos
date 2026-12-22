/**
 * @file icmp-tracer.cc
 * @brief Adapts the legacy trace API to the link-probe diagnostic library.
 */

#include "icmp-tracer.h"

#if defined(XOS_ICMP_TRACER_LINK_PROBE)
#include "../link-probe/async-worker.h"

#include <link-probe/link-probe.h>

#include <new>
#endif

#include <utility>

namespace XOS::NetIcmpTracer {

namespace {

/**
 * @brief Validate the legacy inputs consistently across native and fallback builds.
 * @param destination Hostname or unicast IP address.
 * @param options Legacy probe options.
 * @return True when the inputs can be submitted.
 */
bool IsValid(std::string_view destination, const TraceOptions& options) noexcept {
    return !(
        destination.empty() || destination.find('\0') != std::string_view::npos ||
        options.max_hops_ < 1 || options.max_hops_ > 255 || options.timeout_.count() < 1 ||
        options.timeout_.count() > 60000 ||
        (options.family_ != AddressFamily::ANY && options.family_ != AddressFamily::IPV4 &&
         options.family_ != AddressFamily::IPV6));
}

#if defined(XOS_ICMP_TRACER_LINK_PROBE)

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

/**
 * @brief Map legacy probe settings to the one-sample Link Probe trace.
 * @param options Legacy options, validated by the diagnostic.
 * @return Equivalent Link Probe options.
 */
LinkProbe::Options ToProbeOptions(const TraceOptions& options) noexcept {
    const auto family = options.family_ == AddressFamily::IPV4   ? LinkProbe::AddressFamily::IPV4
                        : options.family_ == AddressFamily::IPV6 ? LinkProbe::AddressFamily::IPV6
                                                                 : LinkProbe::AddressFamily::ANY;
    return {
        .mode_     = LinkProbe::Mode::TRACE,
        .family_   = family,
        .count_    = 1,
        .max_hops_ = options.max_hops_,
        .timeout_  = options.timeout_};
}

/**
 * @brief Move each completed sample into the legacy hop result.
 * @param trace Owned Link Probe trace with one sample per hop.
 * @return Equivalent legacy trace result.
 */
TraceResult ConvertTrace(LinkProbe::Result&& trace) {
    TraceResult result{
        .status_       = ConvertStatus(trace.status_),
        .destination_  = std::move(trace.destination_),
        .native_error_ = trace.native_error_};
    result.hops_.reserve(trace.hops_.size());
    for (auto& hop : trace.hops_) {
        // An interrupted backend may leave a hop without a completed sample.
        if (hop.samples_.empty()) {
            if (result.status_ == TraceStatus::REACHED || result.status_ == TraceStatus::MAX_HOPS) {
                result.status_ = TraceStatus::SYSTEM_ERROR;
            }
            break;
        }
        auto& sample = hop.samples_.front();
        result.hops_.push_back(
            {.hop_limit_       = hop.hop_limit_,
             .status_          = ConvertHop(sample.status_),
             .address_         = std::move(sample.address_),
             .round_trip_time_ = sample.rtt_.value_or(std::chrono::microseconds{})});
    }
    return result;
}

#endif
}  // namespace

/**
 * @brief Execute one ICMP probe per hop through the shared diagnostic backend.
 * @param destination Hostname or IP address borrowed until the call returns.
 * @param options Borrowed limits and address family for the trace.
 * @return Discovered hops and the reason the trace ended.
 * @throws std::bad_alloc If a result or socket address cannot be allocated.
 */
TraceResult Trace(std::string_view destination, const TraceOptions& options) {
    if (!IsValid(destination, options)) {
        return {.status_ = TraceStatus::INVALID_ARGUMENT};
    }

#if defined(XOS_ICMP_TRACER_LINK_PROBE)
    return ConvertTrace(LinkProbe::Run(destination, ToProbeOptions(options)));
#else
    return {};
#endif
}

/**
 * @brief Run the legacy trace using its callback delivery contract.
 * @param destination Hostname or address copied before dispatch.
 * @param completion Owned completion callback.
 * @param options Probe options copied before dispatch.
 * @return True if the callback was accepted. False if it is empty or admission fails.
 * @throws std::system_error If the event loop or name resolver cannot start.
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

    if (!IsValid(destination, options)) {
        completion(TraceResult{.status_ = TraceStatus::INVALID_ARGUMENT});
        return true;
    }

    // The readiness loop owns the socket while the trace is pending.
    return !LinkProbe::Detail::TrySubmitProbe(
        destination,
        ToProbeOptions(options),
        {},
        [completion = std::move(completion)](
            LinkProbe::Result&& trace, std::exception_ptr failure) noexcept {
            TraceResult result{.status_ = TraceStatus::SYSTEM_ERROR};
            if (!failure) {
                try {
                    result = ConvertTrace(std::move(trace));
                } catch (const std::bad_alloc&) {
                    // The callback still receives one completion if result conversion fails.
                }
            }
            completion(std::move(result));
        });
#else
    completion(Trace(destination, options));
    return true;
#endif
}

}  // namespace XOS::NetIcmpTracer
