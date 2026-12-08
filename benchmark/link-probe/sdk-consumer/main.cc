/**
 * @file main.cc
 * @brief Exercises the installed SDK without depending on external network access.
 */

#include <link-probe/link-probe.h>
#include <link-probe/system-support.h>

#include <chrono>

/**
 * @brief Check public entry points and cancellation through the installed package.
 * @return Zero when the installed library and headers work together.
 */
int main() {
    using namespace XOS::LinkProbe;

    // An empty destination is validated even without a native socket backend.
    if (Ping("").status_ != Status::INVALID_ARGUMENT ||
        (IsCurrentSystemSupported() != XOS::SystemSupport::UNSUPPORTED) != IsSupported()) {
        return 1;
    }

    // Cancellation is observable without starting any DNS or socket request.
    XOS::Common::StopSource stop;
    stop.request_stop();
    auto pending = TraceAsync("127.0.0.1", stop.get_token());
    if (pending.wait_for(std::chrono::milliseconds::zero()) != std::future_status::ready ||
        pending.get().status_ != Status::CANCELLED) {
        return 2;
    }

    if (IsSupported()) {
        // This address is intentionally invalid for a unicast probe.
        const auto result = RunAsync("0.0.0.0", {.numeric_only_ = true}).get();
        return result.status_ == Status::RESOLUTION_FAILED ? 0 : 3;
    }

    // Valid requests to a stub must report unsupported through both public interfaces.
    if (Trace("127.0.0.1").status_ != Status::UNSUPPORTED ||
        PingAsync("::1").get().status_ != Status::UNSUPPORTED ||
        CheckTcpAsync("127.0.0.1", 443).get().status_ != Status::UNSUPPORTED) {
        return 4;
    }
    return 0;
}
