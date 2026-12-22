/**
 * @file main.cc
 * @brief Exercises the installed SDK without depending on external network access.
 */

#if defined(_WIN32)
// A Windows application may already have included the platform headers.
#include <windows.h>
#endif

#include <link-probe/link-probe.h>
#include <link-probe/system-support.h>

#include <chrono>
#include <utility>

namespace {

/**
 * @brief Confirm that an unsupported operation completed without scheduling work.
 * @param pending Future returned by the diagnostic.
 * @return True for a ready future reporting unsupported.
 */
bool IsUnsupported(XOS::LinkProbe::ProbeFuture pending) {
    using namespace XOS::LinkProbe;
    ProbeFuture result = std::move(pending);
    if (pending.valid() || !result.valid() ||
        result.wait_for(std::chrono::milliseconds::zero()) != FutureStatus::ready) {
        return false;
    }
    const auto outcome = result.get();
    return !result.valid() && outcome.status_ == Status::UNSUPPORTED && outcome.hops_.empty() &&
           outcome.destination_.empty() && !outcome.IsSuccessful();
}

}  // namespace

/**
 * @brief Check public entry points and cancellation through the installed package.
 * @return Zero when the installed library and headers work together.
 */
int main() {
    using namespace XOS::LinkProbe;

    // Invalid requests must be rejected before cancellation or backend selection.
    if (Ping("").status_ != Status::INVALID_ARGUMENT ||
        (IsCurrentSystemSupported() != XOS::SystemSupport::UNSUPPORTED) != IsSupported()) {
        return 1;
    }

    // Cancellation is observable without starting any DNS or socket request.
    StopSource stop;
    stop.request_stop();
    const auto token = stop.get_token();
    if (Run(std::string_view{"a\0b", 3}, {}, token).status_ != Status::INVALID_ARGUMENT ||
        Run("localhost", {.count_ = 256}, token).status_ != Status::INVALID_ARGUMENT ||
        Run("localhost", {.timeout_ = std::chrono::milliseconds{0}}, token).status_ !=
            Status::INVALID_ARGUMENT ||
        CheckTcpAsync("localhost", 65536, token).get().status_ != Status::INVALID_ARGUMENT ||
        CheckTcp("localhost", 65535, token).status_ != Status::CANCELLED) {
        return 5;
    }
    auto pending = TraceAsync("127.0.0.1", stop.get_token());
    if (pending.wait_for(std::chrono::milliseconds::zero()) != FutureStatus::ready ||
        pending.get().status_ != Status::CANCELLED) {
        return 2;
    }

    if (IsSupported()) {
#if defined(XOS_LINK_PROBE_EXPECT_UNSUPPORTED)
        return 3;
#else
        // This address is intentionally invalid for a unicast probe.
        const auto result = RunAsync("0.0.0.0", {.numeric_only_ = true}).get();
        return result.status_ == Status::RESOLUTION_FAILED ? 0 : 3;
#endif
    }

    // Valid requests to a stub must report unsupported through both public interfaces.
    if (Run("localhost").status_ != Status::UNSUPPORTED || !IsUnsupported(RunAsync("localhost")) ||
        Ping("127.0.0.1").status_ != Status::UNSUPPORTED ||
        Trace("::1").status_ != Status::UNSUPPORTED ||
        CheckTcp("127.0.0.1", 443).status_ != Status::UNSUPPORTED ||
        !IsUnsupported(PingAsync("::1")) || !IsUnsupported(TraceAsync("127.0.0.1")) ||
        !IsUnsupported(CheckTcpAsync("127.0.0.1", 443))) {
        return 4;
    }
    return 0;
}
