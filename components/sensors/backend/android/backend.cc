/**
 * @file backend.cc
 * @brief Reads Android native sensors through per-session NDK event queues.
 */

#include "../platform.h"
#include "../conversion.h"

#include <android/looper.h>
#include <android/sensor.h>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <utility>

namespace XOS::Sensors::Detail {
namespace {

using Pending = Result<std::optional<Reading>>;

/**
 * @brief Android sensor type values shared with android.hardware.Sensor.
 * @details Several standard Android types are missing from older NDK header enums.
 */
constexpr int kHeading                   = 3;
constexpr int kGravity                   = 9;
constexpr int kLinearAcceleration        = 10;
constexpr int kRotationVector            = 11;
constexpr int kRelativeHumidity          = 12;
constexpr int kAmbientTemperature        = 13;
constexpr int kGameRotationVector        = 15;
constexpr int kGeomagneticRotationVector = 20;

/**
 * @brief Obtains the system manager with the application's effective identity.
 * @return Borrowed Android manager, null when the service is unavailable.
 */
ASensorManager* Manager() noexcept {
    // The legacy call resolves the package identity without an Activity or JNI bridge.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    return ASensorManager_getInstance();
#pragma clang diagnostic pop
}

/**
 * @brief Maps standard Android sensor IDs to their portable quantity.
 * @param type Android sensor type number.
 * @return The corresponding kind, or CUSTOM for an unhandled sensor.
 */
Kind KindForType(int type) noexcept {
    switch (type) {
    case ASENSOR_TYPE_ACCELEROMETER:  return Kind::ACCELEROMETER;
    case ASENSOR_TYPE_MAGNETIC_FIELD: return Kind::MAGNETOMETER;
    case ASENSOR_TYPE_GYROSCOPE:      return Kind::GYROSCOPE;
    case ASENSOR_TYPE_LIGHT:          return Kind::LIGHT;
    case ASENSOR_TYPE_PRESSURE:       return Kind::PRESSURE;
    case ASENSOR_TYPE_PROXIMITY:      return Kind::PROXIMITY;
    case kRotationVector:
    case kGameRotationVector:
    case kGeomagneticRotationVector:  return Kind::ROTATION;
    case kRelativeHumidity:           return Kind::HUMIDITY;
    case kAmbientTemperature:         return Kind::AMBIENT_TEMPERATURE;
    case kHeading:                    return Kind::COMPASS;
    default:                          return Kind::CUSTOM;
    }
}

/**
 * @brief Maps an NDK call failure to an API error.
 * @param code Negative native status.
 * @return Actionable portable category and native status.
 */
Error AndroidError(int code) noexcept {
    switch (code) {
    case -EACCES:
    case -EPERM:  return {ErrorCode::PERMISSION_DENIED, code};
    case -EAGAIN:
    case -EBUSY:  return {ErrorCode::BUSY, code};
    case -ENODEV:
    case -EPIPE:  return {ErrorCode::DISCONNECTED, code};
    case -ENOMEM: return {ErrorCode::RESOURCE_EXHAUSTED, code};
    default:      return {ErrorCode::DEVICE_ERROR, code};
    }
}

/**
 * @brief Maps Android magnetic accuracy to a common calibration scale.
 * @param status Android accuracy status.
 * @return Calibration between zero and one, or empty if absent.
 */
std::optional<double> Calibration(int status) noexcept {
    if (status >= 0 && status <= 3) {
        return static_cast<double>(status) / 3.0;
    }
    return std::nullopt;
}

/**
 * @brief Decodes one NDK measurement and applies standardized units.
 * @param event Measurement read from the native stream.
 * @param kind Portable quantity selected at open time.
 * @return Reading or invalid measurement if its event type is unexpected.
 */
Pending Decode(const ASensorEvent& event, Kind kind) {
    const auto& data = event.data;
    Reading     reading;
    reading.timestamp_ = std::chrono::microseconds(event.timestamp / 1000);
    switch (kind) {
    case Kind::ACCELEROMETER: reading.value_ = Vector{data[0], data[1], data[2]}; break;
    case Kind::GYROSCOPE:
        reading.value_ = Vector{data[0] * kDegrees, data[1] * kDegrees, data[2] * kDegrees};
        break;
    case Kind::MAGNETOMETER:
        reading.value_       = Vector{data[0] * 1e-6, data[1] * 1e-6, data[2] * 1e-6};
        reading.calibration_ = Calibration(event.magnetic.status);
        break;
    case Kind::LIGHT:
    case Kind::AMBIENT_TEMPERATURE: reading.value_ = static_cast<double>(data[0]); break;
    case Kind::PRESSURE:            reading.value_ = Pressure{data[0] * 100.0, std::nullopt}; break;
    case Kind::HUMIDITY:            reading.value_ = Humidity{data[0], std::nullopt}; break;
    case Kind::PROXIMITY:
        // Binary Android proximity reports zero centimeters for a near object.
        if (!std::isfinite(data[0]) || data[0] < 0.0) {
            return Pending::Failure({ErrorCode::INVALID_READING});
        }
        reading.value_ = data[0] == 0.0;
        break;
    case Kind::COMPASS:
        reading.value_ = Compass{
            std::fmod(std::fmod(data[0], 360.0) + 360.0, 360.0), Calibration(event.vector.status)};
        break;
    case Kind::ROTATION:
        reading.value_ = RotationFromQuaternion(data[0], data[1], data[2], data[3]);
        if (event.type == kGameRotationVector) {
            // This channel has no external heading reference.
            std::get<Vector>(reading.value_).z_ = 0.0;
        }
        break;
    default: return Pending::Failure({ErrorCode::INVALID_READING});
    }
    return Pending::Success(std::move(reading));
}

/**
 * @brief Retains one queue and releases it on the thread that owns its looper.
 */
class AndroidReader final : public Reader {
public:

    /**
     * @brief Records the borrowed service and selected native channel.
     * @param manager Sensor service that owns event queues.
     * @param sensor Native sensor handle.
     * @param kind Public sensor kind.
     */
    AndroidReader(ASensorManager* manager, const ASensor* sensor, Kind kind) noexcept
        : manager_(manager), sensor_(sensor), kind_(kind) {
    }

    /**
     * @brief Destroys the queue, which unregisters its enabled channel.
     */
    ~AndroidReader() override {
        if (queue_ != nullptr) {
            ASensorManager_destroyEventQueue(manager_, queue_);
        }
    }

    /**
     * @brief Connects to the current thread's looper and enables the native channel.
     * @param requestedRate Requested frequency in hertz, or zero for driver default.
     * @return Success or the native setup failure.
     */
    Result<void> Start(double requestedRate) {
        auto* looper = ALooper_prepare(ALOOPER_PREPARE_ALLOW_NON_CALLBACKS);
        if (looper == nullptr) {
            return Result<void>::Failure({ErrorCode::RESOURCE_EXHAUSTED});
        }

        // A no-op callback avoids reserving event IDs in an application's existing looper.
        queue_ = ASensorManager_createEventQueue(
            manager_, looper, ALOOPER_POLL_CALLBACK, [](int, int, void*) { return 1; }, nullptr);
        if (queue_ == nullptr) {
            return Result<void>::Failure({ErrorCode::DEVICE_ERROR});
        }
        const int enabled = ASensorEventQueue_enableSensor(queue_, sensor_);
        if (enabled < 0) {
            return Result<void>::Failure(AndroidError(enabled));
        }

        const int minimumPeriod = ASensor_getMinDelay(sensor_);
        if (requestedRate > 0.0 && minimumPeriod > 0) {
            const auto period = std::ceil(1000000.0 / requestedRate);
            if (period < minimumPeriod || period > 2147483647.0) {
                return Result<void>::Failure({ErrorCode::UNSUPPORTED_FEATURE});
            }
            const int status =
                ASensorEventQueue_setEventRate(queue_, sensor_, static_cast<int>(period));
            if (status < 0) {
                return Result<void>::Failure(AndroidError(status));
            }
        }
        return Result<void>::Success();
    }

    /**
     * @brief Drains non-sample notifications and returns the next measurement.
     * @return An available reading, empty queue or a service failure.
     */
    Pending Poll() override {
        for (int attempt = 0; attempt < 16; ++attempt) {
            ASensorEvent event{};
            const auto   count = ASensorEventQueue_getEvents(queue_, &event, 1);
            if (count == 0 || count == -EAGAIN || count == -EWOULDBLOCK || count == -EINTR) {
                return Pending::Success(std::nullopt);
            }
            if (count < 0) {
                return Pending::Failure(AndroidError(static_cast<int>(count)));
            }
            if (event.type == ASensor_getType(sensor_)) {
                return Decode(event, kind_);
            }
        }

        // Do not monopolize the caller if only service notifications are arriving.
        return Pending::Success(std::nullopt);
    }

private:

    /**
     * @brief Borrowed system-owned manager and sensor, selected public kind and owned queue.
     */
    ASensorManager*    manager_;
    const ASensor*     sensor_;
    Kind               kind_;
    ASensorEventQueue* queue_ = nullptr;
};

}  // namespace

/**
 * @brief Enumerates supported NDK channels, including secondary devices.
 * @return Sensors reported by the native service or its discovery error.
 */
Result<std::vector<SensorInfo>> DiscoverPlatform() {
    auto* manager = Manager();
    if (manager == nullptr) {
        return Result<std::vector<SensorInfo>>::Failure({ErrorCode::DEVICE_ERROR});
    }

    ASensorList list  = nullptr;
    const int   count = ASensorManager_getSensorList(manager, &list);
    if (count < 0) {
        return Result<std::vector<SensorInfo>>::Failure(AndroidError(count));
    }

    const bool hasModes = ASensorManager_getDefaultSensor(manager, kGravity) != nullptr &&
                          ASensorManager_getDefaultSensor(manager, kLinearAcceleration) != nullptr;
    const auto* rotation = ASensorManager_getDefaultSensor(manager, kRotationVector);
    const auto* magneticRotation =
        ASensorManager_getDefaultSensor(manager, kGeomagneticRotationVector);
    std::vector<SensorInfo> sensors;
    for (int index = 0; index < count; ++index) {
        const auto* sensor = list[index];
        const int   type   = ASensor_getType(sensor);
        const auto  kind   = KindForType(type);
        if (kind == Kind::CUSTOM) {
            continue;
        }

        SensorInfo info;
        info.kind_        = kind;
        info.id_          = "android:" + std::to_string(index);
        const char* name  = ASensor_getName(sensor);
        info.description_ = name != nullptr ? name : "Android sensor";
        info.is_default_  = sensor == ASensorManager_getDefaultSensor(manager, type);
        if (kind == Kind::ROTATION) {
            if (rotation != nullptr) {
                info.is_default_ = sensor == rotation;
            } else if (magneticRotation != nullptr) {
                info.is_default_ = sensor == magneticRotation;
            }
            if (type != kGameRotationVector) {
                info.features_.push_back(Feature::ROTATION_Z);
            }
        }

        if (kind == Kind::ACCELEROMETER && info.is_default_ && hasModes) {
            info.features_.push_back(Feature::ACCELERATION_MODE);
        }
        if (kind == Kind::MAGNETOMETER) {
            info.features_.push_back(Feature::GEO_VALUES);
        }
        sensors.push_back(std::move(info));
    }
    return Result<std::vector<SensorInfo>>::Success(std::move(sensors));
}

/**
 * @brief Resolves the enumerated channel and enables it in an independent queue.
 * @param info Descriptor obtained from the Android catalog.
 * @param options Requested reporting interval and acceleration components.
 * @return The active session reader or the setup error.
 */
Result<std::unique_ptr<Reader>> OpenPlatform(const SensorInfo& info, const Options& options) {
    auto* manager = Manager();
    if (manager == nullptr) {
        return Result<std::unique_ptr<Reader>>::Failure({ErrorCode::DEVICE_ERROR});
    }

    ASensorList list  = nullptr;
    const int   count = ASensorManager_getSensorList(manager, &list);
    if (count < 0) {
        return Result<std::unique_ptr<Reader>>::Failure(AndroidError(count));
    }

    const ASensor* sensor = nullptr;
    for (int index = 0; index < count; ++index) {
        if (info.id_ == "android:" + std::to_string(index) &&
            info.kind_ == KindForType(ASensor_getType(list[index]))) {
            sensor = list[index];
            break;
        }
    }
    if (sensor == nullptr) {
        return Result<std::unique_ptr<Reader>>::Failure({ErrorCode::DISCONNECTED});
    }

    if (options.acceleration_ != AccelerationMode::COMBINED) {
        const int type =
            options.acceleration_ == AccelerationMode::GRAVITY ? kGravity : kLinearAcceleration;
        sensor = ASensorManager_getDefaultSensor(manager, type);
        if (sensor == nullptr) {
            return Result<std::unique_ptr<Reader>>::Failure({ErrorCode::UNSUPPORTED_FEATURE});
        }
    }

    auto       reader  = std::make_unique<AndroidReader>(manager, sensor, info.kind_);
    const auto started = reader->Start(options.rate_hz_);
    if (!started) {
        return Result<std::unique_ptr<Reader>>::Failure(started.GetError());
    }
    return Result<std::unique_ptr<Reader>>::Success(std::move(reader));
}

}  // namespace XOS::Sensors::Detail
