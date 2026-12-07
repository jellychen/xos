/**
 * @file icmp-tracer.cc
 * @brief Validates trace inputs and dispatches to the selected platform backend.
 */

#include "icmp-tracer.h"

#if defined(XOS_ICMP_TRACER_NATIVE)
#include "native-tracer.h"
#endif

#include <string>
#include <utility>
#if defined(XOS_ICMP_TRACER_NATIVE)
#include <new>
#include <thread>
#endif

namespace XOS::NetIcmpTracer {

/**
 * @brief Validate the input and resolve and probe the destination.
 * @param destination Hostname or IP address borrowed until the call returns.
 * @param options Borrowed limits and address family for the trace.
 * @return Discovered hops and the reason the trace ended.
 * @throws std::bad_alloc If a result or socket address cannot be allocated.
 */
TraceResult Trace(std::string_view destination, const TraceOptions& options) {
    TraceResult result;

    // A NUL would truncate the destination passed to the native resolver.
    if (destination.empty() || destination.find('\0') != std::string_view::npos ||
        options.max_hops_ < 1 || options.max_hops_ > 255 || options.timeout_.count() < 1 ||
        options.timeout_.count() > 60000 ||
        (options.family_ != AddressFamily::ANY && options.family_ != AddressFamily::IPV4 &&
         options.family_ != AddressFamily::IPV6)) {
        result.status_ = TraceStatus::INVALID_ARGUMENT;
        return result;
    }

#if defined(XOS_ICMP_TRACER_NATIVE)
    return Detail::TraceNative(std::string(destination), options);
#else
    return result;
#endif
}

/**
 * @brief Run a trace with owned inputs and deliver its result by callback.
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

#if defined(XOS_ICMP_TRACER_NATIVE)
    // The worker owns the inputs and callback independently of the caller's lifetime.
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
    // Without a backend there is no work to schedule or thread dependency to load.
    completion(Trace(destination, options));
#endif
    return true;
}

}  // namespace XOS::NetIcmpTracer
