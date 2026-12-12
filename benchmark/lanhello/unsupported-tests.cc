/**
 * @file unsupported-tests.cc
 * @brief Verifies the portable discovery contract without sockets, workers or exceptions.
 */

#include <lanhello/lanhello.h>

#include <chrono>
#include <cstdio>
#include <utility>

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

#if defined(XOS_LANHELLO_LEGACY_API)
/**
 * @brief Verify the exception-based compatibility entry points use the same error code.
 * @param operation Synchronous operation or ready future retrieval.
 * @return True only for the expected capability error.
 */
template <typename Operation>
bool ThrowsUnsupported(Operation operation) {
    try {
        operation();
    } catch (const std::system_error& error) {
        return error.code() == std::errc::operation_not_supported;
    } catch (...) {
        return false;
    }
    return false;
}
#endif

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
    auto            original = local.ScanAsync(60s);
    auto            scan     = std::move(original);
    bool            passed =
        Check(
            IsCurrentSystemSupported() == XOS::SystemSupport::UNSUPPORTED && !IsSupported(),
            "Expected both capability queries to report unsupported") &&
        Check(local.Id().empty(), "Unsupported publication must not assign an identity") &&
        Check(local.PublicationError() == unsupported, "Publication must report unsupported") &&
        Check(!original.IsReady(), "Moving an immediate fallback must empty the old task") &&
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
             Check(
                 !scan.IsReady() && scan.GetResult().error_ == std::errc::invalid_argument,
                 "The unsupported async result is consumed once") &&
             Check(
                 local.TryScan(0ms).error_ == unsupported &&
                     local.ScanAsync(-1ms).GetResult().error_ == unsupported,
                 "An inactive object must not report a successful empty scan") &&
             passed;

    unsigned   calls        = 0;
    bool       rightError   = false;
    const auto cancellation = local.ScanAsync(
        [&](ScanResult result) {
            ++calls;
            rightError =
                result.error_ == unsupported && result.devices_.empty() && !result.canceled_;
        },
        60s);
    cancellation.Cancel();
    cancellation.Cancel();
    local.ScanAsync(ScanCallback{}, 60s);
    passed = Check(
                 calls == 1 && rightError,
                 "Callback fallback must immediately report unsupported once") &&
             passed;

#if defined(XOS_LANHELLO_LEGACY_API)
    auto future = DiscoverAsync(60s);
    passed      = Check(
                 future.wait_for(0ms) == std::future_status::ready &&
                     ThrowsUnsupported([&] { static_cast<void>(future.get()); }),
                 "The legacy future must be ready with unsupported") &&
             Check(
                 ThrowsUnsupported([] { const Advertiser device("Legacy", 8080); }) &&
                     ThrowsUnsupported([] { static_cast<void>(Discover(0ms)); }) &&
                     ThrowsUnsupported([&] { static_cast<void>(local.Scan(0ms)); }) &&
                     ThrowsUnsupported([&] { static_cast<void>(local.ScanAsync(60s).Get()); }),
                 "Legacy publication and scan APIs must report unsupported") &&
             passed;
#endif
    return passed ? 0 : 1;
}
