/**
 * @file location-tests.cc
 * @brief Verifies parsing, status queries, and asynchronous completion without GPS hardware.
 */

#include "components/location/location.h"
#include "components/location/nmea.h"
#include "components/location/position-feed.h"

#if defined(XOS_TEST_WINDOWS_LOCATION) && __has_include(<locationapi.h>)
#include "components/location/backend/windows/report-events.h"
#endif

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <future>
#include <limits>
#include <stdexcept>
#include <thread>
#include <type_traits>

namespace {

using namespace std::chrono_literals;
using namespace XOS::Location;

/**
 * @brief Stop the test and report the first failing expectation.
 * @param valid Whether the expectation passed.
 * @param message Diagnostic identifying the expectation.
 */
void Require(bool valid, const char* message) {
    if (!valid) {
        std::fprintf(stderr, "%s\n", message);
        std::exit(EXIT_FAILURE);
    }
}

#if defined(XOS_TEST_WINDOWS_LOCATION) && __has_include(<locationapi.h>)
void CheckWindowsNotifications() {
    auto* listener = new Detail::ReportEvents;
    Require(listener->IsReady() && !listener->Failure(), "Invalid initial report state");
    const auto& type = __uuidof(ILatLongReport);
    listener->OnStatusChanged(type, REPORT_ACCESS_DENIED);
    listener->OnLocationChanged(type, nullptr);
    Require(listener->Failure() == Error::PERMISSION_DENIED, "Permission denial lost");
    listener->OnStatusChanged(type, REPORT_ERROR);
    Require(listener->Failure() == Error::PROVIDER_UNAVAILABLE, "Provider failure ignored");
    listener->OnStatusChanged(type, REPORT_NOT_SUPPORTED);
    Require(listener->Failure() == Error::UNSUPPORTED, "Missing provider ignored");
    listener->OnStatusChanged(type, REPORT_RUNNING);
    Require(!listener->Failure(), "Recovered provider retained an old error");
    Require(listener->Release() == 0, "Unexpected listener reference");
}
#endif

/**
 * @brief Create a fixture sentence with a computed transport checksum.
 * @param payload NMEA payload text excluding the leading dollar and checksum.
 * @return Complete sentence with CR and LF.
 */
std::string Sentence(std::string_view payload) {
    unsigned checksum = 0;
    for (unsigned char byte : payload) {
        checksum ^= byte;
    }
    char ending[6]{};
    std::snprintf(ending, sizeof(ending), "*%02X\r\n", checksum);
    return "$" + std::string(payload) + ending;
}

/**
 * @brief Exercise known coordinates, midnight rollover, and no-fix reports.
 */
void CheckNmea() {
    const auto rmc =
        ParseNmeaPosition("$GPRMC,123519,A,4807.038,N,01131.000,E,022.4,084.4,230394,003.1,W*6A");
    Require(bool(rmc), "RMC fixture was rejected");
    Require(std::abs(rmc.GetValue().latitude_ - 48.1173) < 0.000001, "RMC latitude is wrong");
    Require(std::abs(rmc.GetValue().longitude_ - 11.5166667) < 0.000001, "RMC longitude is wrong");
    Require(rmc.GetValue().source_ == PositionSource::SATELLITE, "RMC source is wrong");
    Require(rmc.GetValue().speed_meters_per_second_.has_value(), "RMC speed is missing");

    using namespace std::chrono;
    const auto midnight = sys_days(year(2026) / December / day(8));
    const auto gga      = ParseNmeaPosition(
        Sentence("GNGGA,235959.5,3450.0,S,05830.0,W,1,08,0.9,-12.5,M,0.0,M,,"), midnight + 100ms);
    Require(bool(gga), "GGA fixture was rejected");
    Require(gga.GetValue().timestamp_ == midnight - 500ms, "GGA midnight resolution is wrong");
    Require(gga.GetValue().longitude_ == -58.5, "GGA west longitude is wrong");
    Require(gga.GetValue().altitude_meters_ == -12.5, "GGA altitude is wrong");

    const auto gns = ParseNmeaPosition(
        Sentence("GNGNS,000001.0,3450.0,S,05830.0,W,DA,08,0.9,10.0,0.0,,"), midnight);
    Require(gns && gns.GetValue().altitude_meters_ == 10.0, "GNS fix was not decoded");
    const auto gll = ParseNmeaPosition(Sentence("GNGLL,3450.0,S,05830.0,W,000001.0,A,A"), midnight);
    Require(gll && gll.GetValue().timestamp_ == midnight + 1s, "GLL fix was not decoded");

    const auto invalid = ParseNmeaPosition("$GPGLL,4800,N,01100,E,123456,A*00");
    Require(!invalid && invalid.GetError() == Error::INVALID_DATA, "Bad checksum was accepted");
    const auto outOfRange =
        ParseNmeaPosition(Sentence("GNGLL,3450.0,S,18130.0,W,000001.0,A,A"), midnight);
    Require(
        !outOfRange && outOfRange.GetError() == Error::INVALID_DATA,
        "Out-of-range longitude was accepted");
    const auto noFix = ParseNmeaPosition(Sentence("GNGGA,000100,,,,,0,00,99.99,,,,,,"));
    Require(!noFix && noFix.GetError() == Error::PROVIDER_UNAVAILABLE, "No fix was reported");

    const auto fractional =
        ParseNmeaPosition(Sentence("GNGLL,3450.0,S,05830.0,W,000000.000001,A,A"), midnight);
    Require(
        fractional && fractional.GetValue().timestamp_ == midnight + 1us,
        "A one-microsecond fix lost precision");
    const auto malformedSecond =
        ParseNmeaPosition(Sentence("GNGLL,3450.0,S,05830.0,W,120060.0,A,A"), midnight);
    Require(
        !malformedSecond && malformedSecond.GetError() == Error::INVALID_DATA,
        "Non-midnight leap second was accepted");
    const auto pole =
        ParseNmeaPosition(Sentence("GNGLL,9000.0000000000001,N,05830.0,W,000001.0,A,A"), midnight);
    Require(
        !pole && pole.GetError() == Error::INVALID_DATA,
        "Latitude within rounding distance beyond the pole was accepted");

    const auto oldest       = system_clock::time_point::min();
    const auto newest       = system_clock::time_point::max();
    const auto edgeSentence = Sentence("GNGLL,3450.0,S,05830.0,W,225444,A,A");
    const auto nearMinimum  = ParseNmeaPosition(edgeSentence, oldest);
    const auto nearMaximum  = ParseNmeaPosition(edgeSentence, newest);
    Require(
        !nearMinimum || nearMinimum.GetValue().timestamp_ < oldest + 24h,
        "Calendar resolution wrapped around the minimum clock value");
    Require(
        !nearMaximum || nearMaximum.GetValue().timestamp_ > newest - 24h,
        "Calendar resolution wrapped around the maximum clock value");
}

/**
 * @brief Verify status and position operations share outcomes across delivery modes.
 */
void CheckRequests() {
    // Empty options must still select the future overload.
    static_assert(std::is_same_v<decltype(GetCurrentPositionAsync({})), PositionFuture>);

    const auto support = IsCurrentSystemSupported();
    Require(GetLocationStatus().support_ == support, "Synchronous support status differs");

    const auto status = GetLocationStatusAsync().Get();
    Require(status && status.GetValue().support_ == support, "Future support status differs");
    std::promise<LocationStatusResult> statusPromise;
    Require(
        GetLocationStatusAsync(
            [&](LocationStatusResult result) { statusPromise.set_value(std::move(result)); }),
        "Status callback was not accepted");
    const auto callbackStatus = statusPromise.get_future().get();
    Require(
        callbackStatus && callbackStatus.GetValue().support_ == support,
        "Callback support status differs");

    RequestOptions options;
    options.provider_ = [](const RequestOptions&, auto, const Cancellation&) {
        Position fix;
        fix.latitude_  = 30.5;
        fix.longitude_ = 114.29;
        return PositionResult::Success(fix);
    };
    auto result = GetCurrentPosition(options);
    Require(result && result.GetValue().latitude_ == 30.5, "Synchronous read failed");
    Require(DescribeError(result).empty(), "Successful position reported an error");
    const auto async    = GetCurrentPositionAsync(options);
    const auto resolved = async.Get();
    Require(
        async.IsReady() && resolved && resolved.GetValue().longitude_ == 114.29,
        "Position promise failed");

    std::promise<PositionResult> promise;
    std::atomic_int              calls{0};
    Require(
        GetCurrentPositionAsync(
            [&](PositionResult position) {
                if (calls.fetch_add(1) == 0) {
                    promise.set_value(std::move(position));
                }
            },
            options),
        "Position callback was not accepted");
    Require(bool(promise.get_future().get()), "Position callback received an error");
    Require(calls.load() == 1, "Position callback was delivered more than once");

    options.timeout_   = 0ms;
    const auto invalid = GetCurrentPositionAsync(options).Get();
    Require(!invalid && invalid.GetError() == Error::INVALID_ARGUMENT, "Invalid timeout accepted");
    Require(
        DescribeError(invalid) == DescribeError(Error::INVALID_ARGUMENT),
        "Result error message differs from the error code");
    Require(
        !GetCurrentPositionAsync(PositionCallback{}, options), "Empty position callback accepted");
    Require(!GetLocationStatusAsync({}), "Empty status callback accepted");
    Require(!GetCurrentPositionWithCallback({}, options), "Empty position callback accepted");
    Require(!GetLocationStatusWithCallback({}), "Empty status callback accepted");

    options.timeout_  = 1s;
    options.provider_ = [](const RequestOptions&, auto, const Cancellation&) -> PositionResult {
        throw std::runtime_error("Provider failed");
    };
    const auto failed = GetCurrentPosition(options);
    Require(!failed && failed.GetError() == Error::PLATFORM_ERROR, "Provider exception leaked");

    options.provider_ =
        [](const RequestOptions&, auto, const Cancellation& stop) -> PositionResult {
        stop.Cancel();
        throw std::runtime_error("Provider interrupted while cancelling");
    };
    const auto cancelled = GetCurrentPositionAsync(options).Get();
    Require(
        !cancelled && cancelled.GetError() == Error::CANCELLED,
        "Provider exception masked cancellation");

    options.timeout_  = 1ms;
    options.provider_ = [](const RequestOptions&, auto, const Cancellation&) -> PositionResult {
        std::this_thread::sleep_for(10ms);
        throw std::runtime_error("Provider failed after the deadline");
    };
    const auto timedOut = GetCurrentPosition(options);
    Require(
        !timedOut && timedOut.GetError() == Error::TIMED_OUT,
        "Provider exception masked the deadline");
}

/**
 * @brief Verify feed cache, future delivery, timeout, and cancellation.
 */
void CheckFeed() {
    PositionFeed   feed;
    RequestOptions options;
    options.provider_    = feed.MakeProvider();
    options.timeout_     = 70ms;
    options.maximum_age_ = 1s;

    const auto empty = GetCurrentPosition(options);
    Require(!empty && empty.GetError() == Error::TIMED_OUT, "Empty feed did not time out");

    options.timeout_           = 1s;
    const auto         pending = GetCurrentPositionAsync(options);
    const Cancellation stop;
    const auto         cancelled = GetCurrentPositionAsync(options, stop);
    stop.Cancel();
    const auto stopped = cancelled.Get();
    Require(!stopped && stopped.GetError() == Error::CANCELLED, "Cancellation was not delivered");

    Position fix;
    fix.longitude_ = 102.1;
    fix.latitude_  = std::numeric_limits<double>::infinity();
    Require(!feed.Publish(fix), "Feed accepted invalid coordinates");
    fix.latitude_  = 25;
    fix.timestamp_ = std::chrono::system_clock::now();
    Require(feed.Publish(fix), "Feed rejected valid coordinates");
    const auto delivered = pending.Get();
    Require(delivered && delivered.GetValue().latitude_ == 25, "Waiting feed promise failed");

    // An out-of-order report cannot overwrite a newer fix already published.
    fix.longitude_ = 15;
    fix.timestamp_ -= 2s;
    Require(feed.Publish(fix), "Older valid fix was rejected");
    const auto cached = GetCurrentPosition(options);
    Require(cached && cached.GetValue().longitude_ == 102.1, "An older fix overwrote the feed");

    fix.timestamp_ = std::chrono::system_clock::now() + 24h;
    Require(!feed.Publish(fix), "Future timestamp poisoned the fix cache");
    const auto stillCached = GetCurrentPosition(options);
    Require(
        stillCached && stillCached.GetValue().longitude_ == 102.1,
        "Future fix replaced the last valid fix");

    PositionFeed starting;
    const auto   read    = starting.MakeProvider();
    options.maximum_age_ = 0ms;
    options.provider_ =
        [&](const RequestOptions& request, auto deadline, const Cancellation& stop) {
            Position update;
            update.timestamp_ = std::chrono::system_clock::now();
            Require(starting.Publish(update), "Could not publish the startup fix");
            std::this_thread::sleep_for(10ms);
            return read(request, deadline, stop);
        };
    Require(bool(GetCurrentPositionAsync(options).Get()), "Fresh fix during startup was ignored");
}

/**
 * @brief Check that standalone NMEA messages can complete a single cached fix.
 */
void CheckNmeaFeed() {
    using namespace std::chrono;
    PositionFeed         receiver;
    const auto           timestamp = floor<seconds>(system_clock::now() - 1s);
    const auto           midnight  = floor<days>(timestamp);
    const year_month_day date(midnight);
    const hh_mm_ss       time(timestamp - midnight);

    char gga[128]{};
    char rmc[128]{};
    std::snprintf(
        gga,
        sizeof(gga),
        "GNGGA,%02lld%02lld%02lld.0,3450.0,S,05830.0,W,1,08,0.9,45.5,M,0.0,M,,",
        static_cast<long long>(time.hours().count()),
        static_cast<long long>(time.minutes().count()),
        static_cast<long long>(time.seconds().count()));
    std::snprintf(
        rmc,
        sizeof(rmc),
        "GNRMC,%02lld%02lld%02lld,A,3450.0,S,05830.0,W,22.4,84.4,%02u%02u%02d,,,A",
        static_cast<long long>(time.hours().count()),
        static_cast<long long>(time.minutes().count()),
        static_cast<long long>(time.seconds().count()),
        static_cast<unsigned>(date.day()),
        static_cast<unsigned>(date.month()),
        static_cast<int>(date.year()) % 100);
    Require(bool(receiver.PublishNmea(Sentence(gga))), "Could not publish NMEA altitude");
    Require(bool(receiver.PublishNmea(Sentence(rmc))), "Could not publish NMEA speed and course");

    RequestOptions options;
    options.maximum_age_ = 1min;
    options.timeout_     = 100ms;
    options.provider_    = receiver.MakeProvider();
    const auto fix       = GetCurrentPosition(options);
    Require(
        fix && fix.GetValue().altitude_meters_ == 45.5 && fix.GetValue().speed_meters_per_second_ &&
            fix.GetValue().course_degrees_,
        "A matching NMEA sentence erased other measurements for the fix");
}

}  // namespace

/**
 * @brief Run deterministic location module checks.
 * @return Zero after all checks succeed.
 */
int main() {
#if defined(XOS_TEST_WINDOWS_LOCATION) && __has_include(<locationapi.h>)
    CheckWindowsNotifications();
#endif
    CheckNmea();
    CheckRequests();
    CheckFeed();
    CheckNmeaFeed();
    return EXIT_SUCCESS;
}
