/**
 * @file backend.cc
 * @brief Adapts the Windows Runtime sensor service to the portable reader API.
 */

#include "../platform.h"
#include "../conversion.h"

#include <roapi.h>
#include <winrt/Windows.Devices.Sensors.h>
#include <winrt/Windows.Foundation.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <utility>

namespace XOS::Sensors::Detail {
namespace {

namespace Native = winrt::Windows::Devices::Sensors;
using Pending    = Result<std::optional<Reading>>;
using OpenResult = Result<std::unique_ptr<Reader>>;
using Clock      = std::chrono::steady_clock;

/**
 * @brief Holds a balanced Windows Runtime initialization on the owner thread.
 */
struct Apartment {
    /**
     * @brief COM initialization status. A pre-existing STA is also usable.
     */
    HRESULT status_ = RoInitialize(RO_INIT_MULTITHREADED);

    /**
     * @brief Releases only the initialization acquired by this object.
     */
    ~Apartment() {
        if (SUCCEEDED(status_)) {
            RoUninitialize();
        }
    }
};

/**
 * @brief Translates Windows HRESULTs from the sensor service.
 * @param code Original HRESULT.
 * @return Portable category and diagnostics.
 */
Error WinError(HRESULT code) noexcept {
    switch (code) {
    case E_ACCESSDENIED:                                 return {ErrorCode::PERMISSION_DENIED, code};
    case E_OUTOFMEMORY:                                  return {ErrorCode::RESOURCE_EXHAUSTED, code};
    case HRESULT_FROM_WIN32(ERROR_NOT_READY):
    case HRESULT_FROM_WIN32(ERROR_BUSY):                 return {ErrorCode::BUSY, code};
    case HRESULT_FROM_WIN32(ERROR_DEVICE_NOT_CONNECTED):
    case HRESULT_FROM_WIN32(ERROR_NOT_FOUND):            return {ErrorCode::DISCONNECTED, code};
    case E_INVALIDARG:                                   return {ErrorCode::INVALID_ARGUMENT, code};
    case REGDB_E_CLASSNOTREG:
    case E_NOINTERFACE:
    case E_NOTIMPL:                                      return {ErrorCode::UNSUPPORTED_FEATURE, code};
    default:                                             return {ErrorCode::DEVICE_ERROR, code};
    }
}

/**
 * @brief Retains the projected Windows device and poll closure on one apartment.
 */
class WinReader final : public Reader {
public:

    /**
     * @brief Acquires the current thread's apartment and one sampling callback.
     * @param apartment Initialization lease that outlives the projected objects.
     * @param read Native measurement operation.
     * @param period Minimum time between driver reads.
     */
    WinReader(
        std::unique_ptr<Apartment> apartment,
        std::function<Pending()>   read,
        Clock::duration            period)
        : apartment_(std::move(apartment)), read_(std::move(read)), period_(period) {
    }

    /**
     * @brief Updates samples at a bounded cadence.
     * @return Sample, empty result or a native service failure.
     */
    Pending Poll() override {
        const auto now = Clock::now();
        if (now < next_) {
            return Pending::Success(std::nullopt);
        }
        next_ = now + period_;

        try {
            return read_();
        } catch (const winrt::hresult_error& error) {
            return Pending::Failure(WinError(error.code()));
        }
    }

private:

    /**
     * @brief COM apartment and callback. The callback releases its objects before apartment exit.
     */
    std::unique_ptr<Apartment> apartment_;
    std::function<Pending()>   read_;

    /**
     * @brief Sampling cadence and earliest time for a new driver query.
     */
    Clock::duration   period_;
    Clock::time_point next_ = Clock::time_point::min();
};

/**
 * @brief Converts Windows' discrete orientation enum to the portable values.
 * @param orientation Windows display orientation.
 * @return Corresponding edge or face.
 */
Orientation MapOrientation(Native::SimpleOrientation orientation) noexcept {
    switch (orientation) {
    case Native::SimpleOrientation::NotRotated:                        return Orientation::TOP_UP;
    case Native::SimpleOrientation::Rotated90DegreesCounterclockwise:  return Orientation::LEFT_UP;
    case Native::SimpleOrientation::Rotated180DegreesCounterclockwise: return Orientation::TOP_DOWN;
    case Native::SimpleOrientation::Rotated270DegreesCounterclockwise: return Orientation::RIGHT_UP;
    case Native::SimpleOrientation::Faceup:                            return Orientation::FACE_UP;
    case Native::SimpleOrientation::Facedown:                          return Orientation::FACE_DOWN;
    }
    return Orientation::UNDEFINED;
}

/**
 * @brief Opens a WinRT sensor with timestamped current readings.
 * @tparam Device Projected WinRT sensor type.
 * @tparam Convert Maps the projected reading to a portable sample.
 * @param apartment Apartment initialization lease.
 * @param device Selected device or null when no hardware is available.
 * @param rate Requested application polling rate in hertz.
 * @param convert Unit and coordinate conversion.
 * @return Active stream or a missing-device or rate error.
 */
template <class Device, class Convert>
OpenResult OpenTimed(
    std::unique_ptr<Apartment>& apartment,
    const Device&               device,
    double                      rate,
    Convert                     convert) {
    if (!device) {
        return OpenResult::Failure({ErrorCode::DISCONNECTED});
    }
    const auto   minimum = device.MinimumReportInterval();
    const double maximum = minimum == 0 ? 1000.0 : 1000.0 / minimum;
    if (rate != 0.0 && (rate < 0.1 || rate > maximum)) {
        return OpenResult::Failure({ErrorCode::UNSUPPORTED_FEATURE});
    }
    const auto frequency = rate != 0.0 ? rate : std::min(50.0, maximum);
    const auto period =
        std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(1.0 / frequency));

    // WinRT timestamps are wall-clock values. Use them only to identify repeated driver snapshots.
    const auto poll =
        [device,
         convert,
         previous = std::optional<winrt::Windows::Foundation::DateTime>{}]() mutable -> Pending {
        const auto snapshot = device.GetCurrentReading();
        if (!snapshot || previous == snapshot.Timestamp()) {
            return Pending::Success(std::nullopt);
        }
        previous = snapshot.Timestamp();
        Reading reading;
        reading.value_ = convert(snapshot);
        return Pending::Success(std::move(reading));
    };
    return OpenResult::Success(std::make_unique<WinReader>(std::move(apartment), poll, period));
}

/**
 * @brief Adds a Windows endpoint when its sensor factory returns a device.
 * @param sensors Catalog to extend.
 * @param readingKind Public type for the endpoint.
 * @param id Stable identifier within this backend.
 * @param name Human-readable sensor name.
 * @param get Native factory invoked on the current apartment.
 * @param failure Last hardware access error when resolution fails.
 * @param feature Optional capability shared by this endpoint.
 */
template <class Get>
void Add(
    std::vector<SensorInfo>& sensors,
    Kind                     readingKind,
    const char*              id,
    const char*              name,
    Get                      get,
    std::optional<Error>&    failure,
    std::optional<Feature>   feature = std::nullopt) {
    try {
        const auto device = get();
        if (!device) {
            return;
        }

        SensorInfo info;
        info.kind_        = readingKind;
        info.id_          = id;
        info.description_ = name;
        info.is_default_  = true;
        if (feature) {
            info.features_.push_back(*feature);
        }
        if constexpr (requires { device.MinimumReportInterval(); }) {
            const auto interval = device.MinimumReportInterval();
            info.rates_.push_back({0.1, interval > 0 ? 1000.0 / interval : 1000.0, 0.0});
        }
        sensors.push_back(std::move(info));
    } catch (const winrt::hresult_error& error) {
        const auto status = WinError(error.code());
        if (status.code_ != ErrorCode::UNSUPPORTED_FEATURE || !failure) {
            failure = status;
        }
    }
}

}  // namespace

/**
 * @brief Discovers native Windows sensor endpoints on the caller's apartment.
 * @return Supported devices or the native error if the whole catalog is unavailable.
 */
Result<std::vector<SensorInfo>> DiscoverPlatform() {
    Apartment apartment;
    if (FAILED(apartment.status_) && apartment.status_ != RPC_E_CHANGED_MODE) {
        return Result<std::vector<SensorInfo>>::Failure(WinError(apartment.status_));
    }

    std::vector<SensorInfo> sensors;
    std::optional<Error>    failure;
    Add(
        sensors,
        Kind::ACCELEROMETER,
        "windows:accel",
        "Windows accelerometer",
        [] { return Native::Accelerometer::GetDefault(); },
        failure);
    if (!sensors.empty()) {
        try {
            if (Native::Accelerometer::GetDefault(Native::AccelerometerReadingType::Gravity) &&
                Native::Accelerometer::GetDefault(Native::AccelerometerReadingType::Linear)) {
                sensors.front().features_.push_back(Feature::ACCELERATION_MODE);
            }
        } catch (const winrt::hresult_error&) {
            // Older Windows builds can still provide the standard accelerometer.
        }
    }
    Add(
        sensors,
        Kind::GYROSCOPE,
        "windows:gyro",
        "Windows gyrometer",
        [] { return Native::Gyrometer::GetDefault(); },
        failure);
    Add(
        sensors,
        Kind::MAGNETOMETER,
        "windows:mag",
        "Windows magnetometer",
        [] { return Native::Magnetometer::GetDefault(); },
        failure);
    Add(
        sensors,
        Kind::LIGHT,
        "windows:light",
        "Windows ambient illuminance",
        [] { return Native::LightSensor::GetDefault(); },
        failure);
    Add(
        sensors,
        Kind::COMPASS,
        "windows:compass",
        "Windows magnetic heading",
        [] { return Native::Compass::GetDefault(); },
        failure);
    Add(
        sensors,
        Kind::ROTATION,
        "windows:rotation",
        "Windows absolute attitude",
        [] { return Native::OrientationSensor::GetDefault(Native::SensorReadingType::Absolute); },
        failure,
        Feature::ROTATION_Z);
    Add(
        sensors,
        Kind::ORIENTATION,
        "windows:orientation",
        "Windows simple orientation",
        [] { return Native::SimpleOrientationSensor::GetDefault(); },
        failure);
    Add(
        sensors,
        Kind::PRESSURE,
        "windows:pressure",
        "Windows barometer",
        [] { return Native::Barometer::GetDefault(); },
        failure);

    if (sensors.empty() && failure && failure->code_ != ErrorCode::UNSUPPORTED_FEATURE) {
        return Result<std::vector<SensorInfo>>::Failure(*failure);
    }
    return Result<std::vector<SensorInfo>>::Success(std::move(sensors));
}

/**
 * @brief Opens one selected Windows sensor and establishes its read cadence.
 * @param info Discovered endpoint.
 * @param options Requested rate and acceleration component.
 * @return Active stream or native setup failure.
 */
Result<std::unique_ptr<Reader>> OpenPlatform(const SensorInfo& info, const Options& options) {
    auto apartment = std::make_unique<Apartment>();
    if (FAILED(apartment->status_) && apartment->status_ != RPC_E_CHANGED_MODE) {
        return OpenResult::Failure(WinError(apartment->status_));
    }

    const double rate = options.rate_hz_;
    try {
        switch (info.kind_) {
        case Kind::ACCELEROMETER: {
            auto device = Native::Accelerometer::GetDefault();
            if (options.acceleration_ == AccelerationMode::GRAVITY) {
                device =
                    Native::Accelerometer::GetDefault(Native::AccelerometerReadingType::Gravity);
            } else if (options.acceleration_ == AccelerationMode::USER) {
                device =
                    Native::Accelerometer::GetDefault(Native::AccelerometerReadingType::Linear);
            }
            return OpenTimed(apartment, device, rate, [](const auto& value) {
                return Vector{
                    -value.AccelerationX() * kStandardGravity,
                    -value.AccelerationY() * kStandardGravity,
                    -value.AccelerationZ() * kStandardGravity};
            });
        }
        case Kind::GYROSCOPE:
            return OpenTimed(
                apartment, Native::Gyrometer::GetDefault(), rate, [](const auto& value) {
                    return Vector{
                        value.AngularVelocityX(),
                        value.AngularVelocityY(),
                        value.AngularVelocityZ()};
                });
        case Kind::MAGNETOMETER:
            return OpenTimed(
                apartment, Native::Magnetometer::GetDefault(), rate, [](const auto& value) {
                    return Vector{
                        value.MagneticFieldX() * 1e-6,
                        value.MagneticFieldY() * 1e-6,
                        value.MagneticFieldZ() * 1e-6};
                });
        case Kind::LIGHT:
            return OpenTimed(
                apartment, Native::LightSensor::GetDefault(), rate, [](const auto& value) {
                    return static_cast<double>(value.IlluminanceInLux());
                });
        case Kind::PRESSURE:
            return OpenTimed(
                apartment, Native::Barometer::GetDefault(), rate, [](const auto& value) {
                    return Pressure{value.StationPressureInHectopascals() * 100.0, std::nullopt};
                });
        case Kind::COMPASS:
            return OpenTimed(apartment, Native::Compass::GetDefault(), rate, [](const auto& value) {
                const auto heading = value.HeadingMagneticNorth();
                return Compass{std::fmod(std::fmod(heading, 360.0) + 360.0, 360.0), std::nullopt};
            });
        case Kind::ROTATION:
            return OpenTimed(
                apartment,
                Native::OrientationSensor::GetDefault(Native::SensorReadingType::Absolute),
                rate,
                [](const auto& value) {
                    const auto q = value.Quaternion();
                    return RotationFromQuaternion(q.X(), q.Y(), q.Z(), q.W());
                });
        case Kind::ORIENTATION: {
            if (rate != 0.0) {
                return OpenResult::Failure({ErrorCode::UNSUPPORTED_FEATURE});
            }
            const auto device = Native::SimpleOrientationSensor::GetDefault();
            if (!device) {
                return OpenResult::Failure({ErrorCode::DISCONNECTED});
            }
            const auto poll = [device,
                               previous = std::optional<Orientation>{}]() mutable -> Pending {
                const auto orientation = MapOrientation(device.GetCurrentOrientation());
                if (orientation == previous) {
                    return Pending::Success(std::nullopt);
                }
                previous = orientation;
                Reading reading;
                reading.value_ = orientation;
                return Pending::Success(std::move(reading));
            };
            return OpenResult::Success(std::make_unique<WinReader>(
                std::move(apartment), poll, std::chrono::milliseconds(50)));
        }
        default: return OpenResult::Failure({ErrorCode::NOT_FOUND});
        }
    } catch (const winrt::hresult_error& error) {
        return OpenResult::Failure(WinError(error.code()));
    }
}

}  // namespace XOS::Sensors::Detail
