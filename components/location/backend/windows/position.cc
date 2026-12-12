/**
 * @file position.cc
 * @brief Acquires a one-shot location from Windows Runtime geolocation.
 */

#include "../backend.h"
#include "legacy.h"

#if __has_include(<winrt/Windows.Devices.Geolocation.h>)
#include <algorithm>
#include <cmath>
#include <thread>

#include <windows.h>
#include <roapi.h>
#include <winrt/Windows.Devices.Geolocation.h>
#endif

namespace XOS::Location::Detail {

#if __has_include(<winrt/Windows.Devices.Geolocation.h>)
namespace {

using namespace winrt::Windows::Devices::Geolocation;
using winrt::Windows::Foundation::AsyncStatus;

/**
 * @brief Balance WinRT apartment initialization on the calling thread.
 */
class Apartment {
public:

    /**
     * @brief Initialize an MTA when the caller has no existing COM apartment.
     */
    Apartment() : status_(RoInitialize(RO_INIT_MULTITHREADED)) {
        if (status_ != RPC_E_CHANGED_MODE) {
            winrt::check_hresult(status_);
        }
    }

    /**
     * @brief Release this call's WinRT initialization when it succeeded.
     */
    ~Apartment() {
        if (SUCCEEDED(status_)) {
            RoUninitialize();
        }
    }

private:

    /**
     * @brief Initialization result, including whether this thread already has an STA.
     */
    HRESULT status_;
};

/**
 * @brief Map WinRT provider and privacy errors.
 * @param code Native HRESULT.
 * @return Public error value.
 */
Error MapWindowsError(winrt::hresult code) noexcept {
    if (code == E_ACCESSDENIED || code == HRESULT_FROM_WIN32(ERROR_ACCESS_DISABLED_BY_POLICY)) {
        return Error::PERMISSION_DENIED;
    }
    if (code == HRESULT_FROM_WIN32(ERROR_TIMEOUT) || code == HRESULT_FROM_WIN32(WAIT_TIMEOUT)) {
        return Error::TIMED_OUT;
    }
    if (code == REGDB_E_CLASSNOTREG || code == E_NOINTERFACE || code == E_NOTIMPL ||
        code == HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED)) {
        return Error::UNSUPPORTED;
    }
    if (code == HRESULT_FROM_WIN32(ERROR_NO_DATA) ||
        code == HRESULT_FROM_WIN32(ERROR_SERVICE_NOT_ACTIVE)) {
        return Error::PROVIDER_UNAVAILABLE;
    }
    return Error::PLATFORM_ERROR;
}

}  // namespace
#endif

/**
 * @brief Acquire one WinRT position with the caller's time and cache policy.
 * @param options Accuracy and cache preferences.
 * @param deadline End of the total positioning budget.
 * @param stop Shared cancellation handle.
 * @return Position or a typed failure.
 */
PositionResult
GetSystemPosition(const RequestOptions& options, Deadline deadline, const Cancellation& stop) {
#if __has_include(<winrt/Windows.Devices.Geolocation.h>)
    try {
        const Apartment  apartment;
        const Geolocator locator;
        locator.DesiredAccuracy(
            options.high_accuracy_ ? PositionAccuracy::High : PositionAccuracy::Default);
        if (locator.LocationStatus() == PositionStatus::Disabled) {
            // WinRT uses Disabled for denied app access as well as system privacy settings.
            return PositionResult::Failure(Error::PERMISSION_DENIED);
        }
        if (locator.LocationStatus() == PositionStatus::NotAvailable) {
            return PositionResult::Failure(Error::PROVIDER_UNAVAILABLE);
        }

        const auto operation =
            locator.GetGeopositionAsync(options.maximum_age_, Remaining(deadline));
        while (operation.Status() == AsyncStatus::Started) {
            const auto wait = std::min(Remaining(deadline), std::chrono::milliseconds(25));
            if (stop.IsCancelled() || wait.count() == 0) {
                operation.Cancel();
                return PositionResult::Failure(
                    stop.IsCancelled() ? Error::CANCELLED : Error::TIMED_OUT);
            }
            std::this_thread::sleep_for(wait);
        }
        if (operation.Status() == AsyncStatus::Canceled) {
            return PositionResult::Failure(Error::CANCELLED);
        }
        const auto coordinate = operation.GetResults().Coordinate();
        const auto point      = coordinate.Point();
        const auto geodetic   = point.Position();
        Position   position;
        position.latitude_  = geodetic.Latitude;
        position.longitude_ = geodetic.Longitude;
        position.timestamp_ = winrt::clock::to_sys(coordinate.Timestamp());
        if (const auto accuracy = coordinate.AltitudeAccuracy();
            accuracy && accuracy.Value() >= 0) {
            position.vertical_accuracy_meters_ = accuracy.Value();
            position.altitude_meters_          = geodetic.Altitude;
        }
        if (coordinate.Accuracy() >= 0) {
            position.horizontal_accuracy_meters_ = coordinate.Accuracy();
        }
        if (const auto speed = coordinate.Speed(); speed && speed.Value() >= 0) {
            position.speed_meters_per_second_ = speed.Value();
        }
        if (const auto heading = coordinate.Heading();
            heading && heading.Value() >= 0 && heading.Value() < 360) {
            position.course_degrees_ = heading.Value();
        }
        switch (coordinate.PositionSource()) {
        case winrt::Windows::Devices::Geolocation::PositionSource::Satellite:
            position.source_ = XOS::Location::PositionSource::SATELLITE;
            break;
        case winrt::Windows::Devices::Geolocation::PositionSource::WiFi:
        case winrt::Windows::Devices::Geolocation::PositionSource::Cellular:
        case winrt::Windows::Devices::Geolocation::PositionSource::IPAddress:
            position.source_ = XOS::Location::PositionSource::NETWORK;
            break;
        default: break;
        }
        return PositionResult::Success(position);
    } catch (const winrt::hresult_error& error) {
        const auto failure = MapWindowsError(error.code());
        if (failure == Error::UNSUPPORTED) {
            return GetLegacyWindowsPosition(options, deadline, stop);
        }
        return PositionResult::Failure(failure);
    }
#else
    return GetLegacyWindowsPosition(options, deadline, stop);
#endif
}

/**
 * @brief Inspect the Windows location provider without prompting.
 * @param status Output snapshot. WinRT can report a disabled provider without exposing its cause.
 */
void QuerySystemStatus(LocationStatus& status) {
#if __has_include(<winrt/Windows.Devices.Geolocation.h>)
    try {
        const Apartment  apartment;
        const Geolocator locator;
        switch (locator.LocationStatus()) {
        case PositionStatus::Disabled: status.permission_ = LocationPermissionStatus::DENIED; break;
        case PositionStatus::Ready:
            status.permission_ = LocationPermissionStatus::GRANTED;
            status.services_   = LocationServiceStatus::ENABLED;
            break;
        case PositionStatus::Initializing:
        case PositionStatus::NoData:       status.services_ = LocationServiceStatus::ENABLED; break;
        default:                           break;
        }
    } catch (const winrt::hresult_error& error) {
        const auto failure = MapWindowsError(error.code());
        if (failure == Error::UNSUPPORTED) {
            QueryLegacyWindowsStatus(status);
        } else if (failure == Error::PERMISSION_DENIED) {
            status.permission_ = LocationPermissionStatus::DENIED;
        }
    }
#else
    QueryLegacyWindowsStatus(status);
#endif
}

}  // namespace XOS::Location::Detail
