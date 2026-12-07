/**
 * @file unsupported-tests.cc
 * @brief Verifies the portable discovery contract without sockets, workers or exceptions.
 */

#include <lanhello/lanhello.h>

#include <chrono>
#include <cstdio>

namespace {

/**
 * @brief Report a failed expectation without requiring exceptions.
 * @param success Test result.
 * @param message Diagnostic for a failure.
 * @return True when the assertion passed.
 */
bool Check(bool success, const char* message) {
    if (!success) {
        std::fprintf(stderr, "%s\n", message);
    }
    return success;
}

}  // namespace

/**
 * @brief Verify unsupported publication, synchronous results and ready async results.
 * @return Zero when all fallbacks reported unsupported.
 */
int main() {
    using namespace std::chrono_literals;
    using namespace XOS::LanHello;

    constexpr auto  unsupported = std::errc::operation_not_supported;
    const Discovery local("Portable client", 8080);
    auto            scan = local.ScanAsync(60s);
    bool            passed =
        Check(!IsSupported(), "Expected no native multicast backend") &&
        Check(local.Id().empty(), "Unsupported publication must not assign an identity") &&
        Check(local.PublicationError() == unsupported, "Publication must report unsupported") &&
        Check(scan.IsReady(), "Async fallback must finish without waiting or starting a worker");

    const auto sync = local.TryScan(60s);
    scan.Cancel();
    const auto async = scan.GetResult();
    passed           = Check(
                 sync.error_ == unsupported && sync.devices_.empty(),
                 "A blocking scan must report unsupported") &&
             Check(
                 async.error_ == unsupported && async.devices_.empty(),
                 "An async scan must report unsupported") &&
             Check(!scan.IsReady(), "The unsupported async result is consumed once") && passed;

#if defined(XOS_LANHELLO_LEGACY_API)
    auto future = DiscoverAsync(60s);
    bool caught = false;
    try {
        static_cast<void>(future.get());
    } catch (const std::system_error& error) {
        caught = error.code() == unsupported;
    }
    passed = Check(caught, "The legacy future must carry unsupported") && passed;
#endif
    return passed ? 0 : 1;
}
