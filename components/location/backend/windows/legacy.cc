/**
 * @file legacy.cc
 * @brief Adapts the Windows desktop COM location service for older systems and MinGW.
 */

#include "legacy.h"

#include "report-events.h"

#if __has_include(<locationapi.h>)
#include <algorithm>
#include <cmath>
#include <memory>

#include <windows.h>
#include <locationapi.h>
#endif

namespace XOS::Location::Detail {

#if __has_include(<locationapi.h>)
namespace {

/**
 * @brief Retains a COM apartment reference for the duration of a desktop location operation.
 */
class LegacyApartment {
public:

    /**
     * @brief Release the reference when this operation initialized or retained a COM apartment.
     */
    ~LegacyApartment() {
        if (SUCCEEDED(result_)) {
            CoUninitialize();
        }
    }

    /**
     * @brief Check whether the current apartment can create a Win32 location object.
     * @return True if initialization succeeded or an existing STA can be reused.
     */
    [[nodiscard]] bool IsReady() const noexcept {
        return SUCCEEDED(result_) || result_ == RPC_E_CHANGED_MODE;
    }

private:

    /**
     * @brief COM initialization result used to balance successful calls.
     */
    HRESULT result_ = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
};

/**
 * @brief Release a borrowed COM object's owned interface reference.
 * @param instance Interface pointer owned by a smart pointer.
 */
void Release(IUnknown* instance) {
    instance->Release();
}

/**
 * @brief Retain a COM-owned interface without an SDK-specific smart pointer.
 */
template <class Interface>
using ComPtr = std::unique_ptr<Interface, decltype(&Release)>;

/**
 * @brief Create a Windows location provider in the caller's COM apartment.
 * @return Owned interface or a capability/permission error.
 */
Common::Result<ComPtr<ILocation>, Error> OpenLegacyProvider() {
    using Result         = Common::Result<ComPtr<ILocation>, Error>;
    ILocation*    raw    = nullptr;
    const HRESULT result = CoCreateInstance(
        __uuidof(::Location),
        nullptr,
        CLSCTX_INPROC_SERVER,
        __uuidof(ILocation),
        reinterpret_cast<void**>(&raw));
    if (FAILED(result)) {
        return Result::Failure(
            result == E_ACCESSDENIED ? Error::PERMISSION_DENIED : Error::PROVIDER_UNAVAILABLE);
    }
    return Result::Success(ComPtr<ILocation>(raw, &Release));
}

/**
 * @brief Copy location and time from the COM latitude/longitude report.
 * @param report Owned report borrowed for this conversion.
 * @return Fix or malformed/provider error.
 */
PositionResult ConvertReport(ILocationReport& report) {
    ILatLongReport* raw = nullptr;
    if (FAILED(report.QueryInterface(__uuidof(ILatLongReport), reinterpret_cast<void**>(&raw)))) {
        return PositionResult::Failure(Error::INVALID_DATA);
    }

    const ComPtr<ILatLongReport> coordinates(raw, &Release);
    Position                     fix;
    SYSTEMTIME                   timestamp{};
    FILETIME                     filetime{};
    if (FAILED(coordinates->GetLatitude(&fix.latitude_)) ||
        FAILED(coordinates->GetLongitude(&fix.longitude_)) ||
        FAILED(coordinates->GetTimestamp(&timestamp)) ||
        !SystemTimeToFileTime(&timestamp, &filetime)) {
        return PositionResult::Failure(Error::INVALID_DATA);
    }
    const auto ticks =
        (static_cast<unsigned long long>(filetime.dwHighDateTime) << 32) | filetime.dwLowDateTime;
    // FILETIME counts 100 ns intervals since 1601; the public clock uses the Unix epoch.
    constexpr auto kUnixEpoch = 116'444'736'000'000'000ULL;
    if (ticks < kUnixEpoch || ticks - kUnixEpoch >= 90'000'000'000'000'000ULL) {
        return PositionResult::Failure(Error::INVALID_DATA);
    }
    using WindowsTicks = std::chrono::duration<long long, std::ratio<1, 10'000'000>>;
    fix.timestamp_     = std::chrono::system_clock::time_point(
        std::chrono::duration_cast<std::chrono::system_clock::duration>(
            WindowsTicks(static_cast<long long>(ticks - kUnixEpoch))));

    double value = 0;
    if (SUCCEEDED(coordinates->GetErrorRadius(&value)) && std::isfinite(value) && value >= 0) {
        fix.horizontal_accuracy_meters_ = value;
    }
    if (SUCCEEDED(coordinates->GetAltitude(&value)) && std::isfinite(value)) {
        fix.altitude_meters_ = value;
    }
    if (SUCCEEDED(coordinates->GetAltitudeError(&value)) && std::isfinite(value) && value >= 0) {
        fix.vertical_accuracy_meters_ = value;
    }
    return PositionResult::Success(fix);
}

}  // namespace
#endif

/**
 * @brief Subscribe and read a Win32 location report within the request budget.
 * @param options Desired accuracy and maximum age.
 * @param deadline End of the wait.
 * @param stop Shared cancellation handle.
 * @return Fix or Win32 provider failure.
 */
PositionResult GetLegacyWindowsPosition(
    const RequestOptions& options,
    Deadline              deadline,
    const Cancellation&   stop) {
#if __has_include(<locationapi.h>)
    const LegacyApartment apartment;
    if (!apartment.IsReady()) {
        return PositionResult::Failure(Error::PLATFORM_ERROR);
    }
    const auto provider = OpenLegacyProvider();
    if (!provider) {
        return PositionResult::Failure(provider.GetError());
    }
    auto*       location   = provider.GetValue().get();
    const auto& reportType = __uuidof(ILatLongReport);
    const auto  accuracy =
        options.high_accuracy_ ? LOCATION_DESIRED_ACCURACY_HIGH : LOCATION_DESIRED_ACCURACY_DEFAULT;
    location->SetDesiredAccuracy(reportType, accuracy);

    // Register for fresh reports before checking the provider's current cached report.
    const ComPtr<ReportEvents> listener(new ReportEvents, &Release);
    if (!listener->IsReady()) {
        return PositionResult::Failure(Error::PLATFORM_ERROR);
    }
    const HRESULT registered = location->RegisterForReport(listener.get(), reportType, 0);
    if (FAILED(registered)) {
        return PositionResult::Failure(
            registered == E_ACCESSDENIED ? Error::PERMISSION_DENIED : Error::PROVIDER_UNAVAILABLE);
    }
    const auto unsubscribe = [](ILocation* instance) {
        instance->UnregisterForReport(__uuidof(ILatLongReport));
    };
    const std::unique_ptr<ILocation, decltype(unsubscribe)> subscription(location, unsubscribe);

    const auto earliest = EarliestFix(options, deadline);
    while (!stop.IsCancelled() && Remaining(deadline).count() > 0) {
        ILocationReport*              raw    = nullptr;
        const HRESULT                 result = location->GetReport(reportType, &raw);
        const ComPtr<ILocationReport> report(raw, &Release);
        if (result == E_ACCESSDENIED) {
            return PositionResult::Failure(Error::PERMISSION_DENIED);
        }
        if (result == HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED) || result == E_FAIL) {
            return PositionResult::Failure(Error::PROVIDER_UNAVAILABLE);
        }
        if (SUCCEEDED(result) && report) {
            const auto fix = ConvertReport(*report);
            if (!fix || IsUsable(fix.GetValue(), earliest)) {
                return fix;
            }
        }
        if (FAILED(result) && result != HRESULT_FROM_WIN32(ERROR_NO_DATA)) {
            return PositionResult::Failure(Error::PLATFORM_ERROR);
        }
        listener->Wait(std::min(Remaining(deadline), std::chrono::milliseconds(25)));
    }
    return PositionResult::Failure(stop.IsCancelled() ? Error::CANCELLED : Error::TIMED_OUT);
#else
    static_cast<void>(options);
    static_cast<void>(deadline);
    static_cast<void>(stop);
    return PositionResult::Failure(Error::UNSUPPORTED);
#endif
}

/**
 * @brief Read the Win32 sensor status without requesting authorization.
 * @param status Runtime snapshot.
 */
void QueryLegacyWindowsStatus(LocationStatus& status) {
#if __has_include(<locationapi.h>)
    const LegacyApartment apartment;
    if (!apartment.IsReady()) {
        return;
    }
    const auto provider = OpenLegacyProvider();
    if (!provider) {
        return;
    }
    LOCATION_REPORT_STATUS reportStatus{};
    if (SUCCEEDED(provider.GetValue()->GetReportStatus(__uuidof(ILatLongReport), &reportStatus))) {
        switch (reportStatus) {
        case REPORT_ACCESS_DENIED: status.permission_ = LocationPermissionStatus::DENIED; break;
        case REPORT_INITIALIZING:
        case REPORT_RUNNING:       status.services_ = LocationServiceStatus::ENABLED; break;
        default:                   break;
        }
    }
#else
    static_cast<void>(status);
#endif
}

}  // namespace XOS::Location::Detail
