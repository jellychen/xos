/**
 * @file unsupported-tests.cc
 * @brief Verifies all delivery modes without a system position source or a worker pool.
 */

#if defined(_WIN32)
#include <windows.h>
#include <winsvc.h>
constexpr auto kWindowsDisabled = SERVICE_DISABLED;
#endif

#include "components/location/location.h"

#if defined(_WIN32)
static_assert(SERVICE_DISABLED == kWindowsDisabled);
#endif

#include <cstdio>
#include <cstdlib>

namespace {

using namespace XOS::Location;

/**
 * @brief Fail with a diagnostic even in release and exception-free builds.
 * @param passed Whether the check succeeded.
 * @param message Diagnostic for a failed check.
 */
void Require(bool passed, const char* message) {
    if (!passed) {
        std::fprintf(stderr, "%s\n", message);
        std::exit(EXIT_FAILURE);
    }
}

/**
 * @brief Check that missing system support does not imply denial or a disabled switch.
 * @param status Snapshot from a synchronous or asynchronous query.
 */
void CheckStatus(const LocationStatus& status) {
    Require(!DescribeError(Error::LOCATION_SERVICE_DISABLED).empty(), "Missing service error");
    Require(status.support_ == XOS::SystemSupport::UNSUPPORTED, "Unexpected system support");
    Require(status.services_ == LocationServiceStatus::UNKNOWN, "Unexpected switch state");
    Require(status.permission_ == LocationPermissionStatus::UNKNOWN, "Unexpected permission");
}

/**
 * @brief Verify the system position error through the public result API.
 * @param result Completed system request.
 */
void CheckPosition(const PositionResult& result) {
    Require(!result && result.GetError() == Error::UNSUPPORTED, "Expected UNSUPPORTED");
    Require(!DescribeError(result).empty(), "Missing error description");
}

}  // namespace

/**
 * @brief Check the portable backend and an explicitly supplied host provider.
 * @return Zero when the support query and all request forms agree.
 */
int main() {
    Require(IsCurrentSystemSupported() == XOS::SystemSupport::UNSUPPORTED, "False support");
    CheckStatus(GetLocationStatus());
    CheckPosition(GetCurrentPosition());

    /*
     * A missing backend can complete immediately on hosts without threads or a scheduler.
     */
    const auto status   = GetLocationStatusAsync();
    const auto position = GetCurrentPositionAsync();
    Require(status.IsReady() && position.IsReady(), "Unsupported requests still pending");
    const auto snapshot = status.Get();
    Require(bool(snapshot), "The status query itself should succeed");
    CheckStatus(snapshot.GetValue());
    CheckPosition(position.Get());

    /*
     * Both callbacks must receive one result, including when delivery is inline.
     */
    int statusCalls   = 0;
    int positionCalls = 0;
    Require(
        GetLocationStatusAsync([&](const LocationStatusResult& result) {
            Require(bool(result), "Missing status callback result");
            CheckStatus(result.GetValue());
            ++statusCalls;
        }),
        "Status callback rejected");
    Require(
        GetCurrentPositionAsync([&](const PositionResult& result) {
            CheckPosition(result);
            ++positionCalls;
        }),
        "Position callback rejected");
    Require(statusCalls == 1 && positionCalls == 1, "Incorrect callback count");

    /*
     * External sources bypass the system backend without changing its support level.
     */
    RequestOptions options;
    options.provider_ = [](const RequestOptions&, auto, const Cancellation&) {
        Position fix;
        fix.latitude_  = 31;
        fix.longitude_ = 121;
        return PositionResult::Success(fix);
    };
    const auto external = GetCurrentPosition(options);
    Require(external && external.GetValue().latitude_ == 31, "Host provider was blocked");
    CheckStatus(GetLocationStatus());
    return EXIT_SUCCESS;
}
