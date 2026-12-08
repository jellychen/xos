/**
 * @file backend.cc
 * @brief Adapts the OpenHarmony native sensor service.
 */

#include "../platform.h"
#include "../conversion.h"
#include "../sample-queue.h"

#include <sensors/oh_sensor.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace XOS::Sensors::Detail {
namespace {

using Pending    = Result<std::optional<Reading>>;
using OpenResult = Result<std::unique_ptr<Reader>>;

/**
 * @brief Routed channels are indexed by native type. Only one subscription per type is owned.
 */
constexpr auto kSlots = static_cast<std::size_t>(SENSOR_TYPE_ORIENTATION) + 3;

/**
 * @brief Serializes ownership of native types without locking across service calls.
 */
std::mutex                                       kRoutingMutex;
std::array<std::shared_ptr<SampleQueue>, kSlots> kRoutes;

/**
 * @brief Maps service statuses to portable error categories.
 * @param status Native status from the Sensor Service Kit.
 * @return Translated error retaining the native status.
 */
Error HarmonyError(int status) noexcept {
    switch (status) {
    case SENSOR_PERMISSION_DENIED: return {ErrorCode::PERMISSION_DENIED, status};
    case SENSOR_PARAMETER_ERROR:   return {ErrorCode::INVALID_ARGUMENT, status};
    default:                       return {ErrorCode::DEVICE_ERROR, status};
    }
}

/**
 * @brief Converts public channels from their native type number.
 * @param type Type from the native enumeration.
 * @return Supported portable quantity, or CUSTOM for an unmapped channel.
 */
Kind MapKind(Sensor_Type type) noexcept {
    switch (type) {
    case SENSOR_TYPE_ACCELEROMETER:  return Kind::ACCELEROMETER;
    case SENSOR_TYPE_GYROSCOPE:      return Kind::GYROSCOPE;
    case SENSOR_TYPE_AMBIENT_LIGHT:  return Kind::LIGHT;
    case SENSOR_TYPE_MAGNETIC_FIELD: return Kind::MAGNETOMETER;
    case SENSOR_TYPE_BAROMETER:      return Kind::PRESSURE;
    case SENSOR_TYPE_PROXIMITY:      return Kind::PROXIMITY;
    case SENSOR_TYPE_ORIENTATION:    return Kind::ROTATION;
    default:                         return Kind::CUSTOM;
    }
}

/**
 * @brief Finds the callback buffer belonging to a native type.
 * @param type Type carried by a native sensor event.
 * @return Shared queue or null when the endpoint is closed.
 */
std::shared_ptr<SampleQueue> FindRoute(Sensor_Type type) {
    const auto index = static_cast<std::size_t>(type);
    if (index >= kRoutes.size()) {
        return {};
    }
    const std::lock_guard lock(kRoutingMutex);
    return kRoutes[index];
}

/**
 * @brief Copies native sensor data before the service returns from its callback.
 * @param event Borrowed event valid only during the callback.
 */
void Receive(Sensor_Event* event) {
    Sensor_Type type = SENSOR_TYPE_ACCELEROMETER;
    if (event == nullptr || OH_SensorEvent_GetType(event, &type) != SENSOR_SUCCESS) {
        return;
    }

    auto samples = FindRoute(type);
    if (!samples) {
        return;
    }

    float*        values = nullptr;
    std::uint32_t count  = 0;
    if (OH_SensorEvent_GetData(event, &values, &count) != SENSOR_SUCCESS || values == nullptr ||
        count == 0) {
        samples->Fail({ErrorCode::INVALID_READING});
        return;
    }

    std::int64_t timestamp = 0;
    Reading      reading;
    if (OH_SensorEvent_GetTimestamp(event, &timestamp) == SENSOR_SUCCESS) {
        reading.timestamp_ = std::chrono::microseconds(timestamp / 1000);
    }

    if (type == SENSOR_TYPE_AMBIENT_LIGHT) {
        reading.value_ = static_cast<double>(values[0]);
    } else if (type == SENSOR_TYPE_BAROMETER) {
        reading.value_ = Pressure{values[0] * 100.0, std::nullopt};
    } else if (type == SENSOR_TYPE_PROXIMITY && std::isfinite(values[0]) && values[0] >= 0.0f) {
        reading.value_ = values[0] == 0.0f;
    } else if (type == SENSOR_TYPE_PROXIMITY || count < 3) {
        samples->Fail({ErrorCode::INVALID_READING});
        return;
    } else if (type == SENSOR_TYPE_ORIENTATION) {
        reading.value_ = Vector{values[1], values[2], std::remainder(values[0], 360.0)};
    } else {
        const double scale       = type == SENSOR_TYPE_GYROSCOPE        ? kDegrees
                                   : type == SENSOR_TYPE_MAGNETIC_FIELD ? 1e-6
                                                                        : 1.0;
        reading.value_           = Vector{values[0] * scale, values[1] * scale, values[2] * scale};
        Sensor_Accuracy accuracy = SENSOR_ACCURACY_UNRELIABLE;
        if (type == SENSOR_TYPE_MAGNETIC_FIELD &&
            OH_SensorEvent_GetAccuracy(event, &accuracy) == SENSOR_SUCCESS) {
            reading.calibration_ = static_cast<double>(accuracy) / 3.0;
        }
    }
    samples->Push(std::move(reading));
}

/**
 * @brief Owns one Sensor Service Kit subscription and its callback registration.
 */
class HarmonyReader final : public Reader {
public:

    /**
     * @brief Acquires native handles and reserves callback queue storage.
     * @param type Native quantity resolved from the public identifier.
     * @param capacity Bound on queued readings.
     */
    HarmonyReader(Sensor_Type type, std::size_t capacity)
        : type_(type),
          samples_(std::make_shared<SampleQueue>(capacity)),
          id_(OH_Sensor_CreateSubscriptionId(), OH_Sensor_DestroySubscriptionId),
          subscriber_(OH_Sensor_CreateSubscriber(), OH_Sensor_DestroySubscriber) {
    }

    /**
     * @brief Unsubscribes before releasing the registered callback route.
     */
    ~HarmonyReader() override {
        if (subscribed_) {
            static_cast<void>(OH_Sensor_Unsubscribe(id_.get(), subscriber_.get()));
        }
        if (reserved_) {
            const std::lock_guard lock(kRoutingMutex);
            kRoutes[static_cast<std::size_t>(type_)].reset();
        }
    }

    /**
     * @brief Configures and subscribes a single native motion or environmental endpoint.
     * @param interval Sampling interval in nanoseconds.
     * @return Success or the precise registration failure.
     */
    Result<void> Start(std::int64_t interval) {
        const std::unique_ptr<
            Sensor_SubscriptionAttribute,
            decltype(&OH_Sensor_DestroySubscriptionAttribute)>
            attributes(
                OH_Sensor_CreateSubscriptionAttribute(), OH_Sensor_DestroySubscriptionAttribute);
        if (!attributes || !id_ || !subscriber_) {
            return Result<void>::Failure({ErrorCode::RESOURCE_EXHAUSTED});
        }

        int status = OH_SensorSubscriptionId_SetType(id_.get(), type_);
        if (status == SENSOR_SUCCESS) {
            status = OH_SensorSubscriptionAttribute_SetSamplingInterval(attributes.get(), interval);
        }
        if (status == SENSOR_SUCCESS) {
            status = OH_SensorSubscriber_SetCallback(subscriber_.get(), Receive);
        }
        if (status != SENSOR_SUCCESS) {
            return Result<void>::Failure(HarmonyError(status));
        }

        // Route the first callback even if it arrives before the service returns success.
        {
            const std::lock_guard lock(kRoutingMutex);
            auto&                 route = kRoutes[static_cast<std::size_t>(type_)];
            if (route) {
                return Result<void>::Failure({ErrorCode::BUSY});
            }
            route     = samples_;
            reserved_ = true;
        }

        status = OH_Sensor_Subscribe(id_.get(), attributes.get(), subscriber_.get());
        if (status != SENSOR_SUCCESS) {
            return Result<void>::Failure(HarmonyError(status));
        }
        subscribed_ = true;
        return Result<void>::Success();
    }

    /**
     * @brief Delivers data received by the native callback.
     * @return Buffered reading, no current data or a decoding failure.
     */
    Pending Poll() override {
        return samples_->Poll();
    }

private:

    /**
     * @brief Native route, callback queue and subscription handles.
     */
    Sensor_Type                                                                        type_;
    std::shared_ptr<SampleQueue>                                                       samples_;
    std::unique_ptr<Sensor_SubscriptionId, decltype(&OH_Sensor_DestroySubscriptionId)> id_;
    std::unique_ptr<Sensor_Subscriber, decltype(&OH_Sensor_DestroySubscriber)>         subscriber_;

    /**
     * @brief Separates route ownership from native subscription success during rollback.
     */
    bool reserved_   = false;
    bool subscribed_ = false;
};

}  // namespace

/**
 * @brief Enumerates user-accessible Sensor Service Kit channels by native type.
 * @return A catalog snapshot or a typed service or allocation error.
 */
Result<std::vector<SensorInfo>> DiscoverPlatform() {
    std::uint32_t count  = 0;
    int           status = OH_Sensor_GetInfos(nullptr, &count);
    if (status != SENSOR_SUCCESS) {
        return Result<std::vector<SensorInfo>>::Failure(HarmonyError(status));
    }
    std::vector<SensorInfo> sensors;
    if (count == 0) {
        return Result<std::vector<SensorInfo>>::Success(std::move(sensors));
    }

    const auto allocated = count;
    const auto destroy   = [allocated](Sensor_Info** infos) {
        static_cast<void>(OH_Sensor_DestroyInfos(infos, allocated));
    };
    const std::unique_ptr<Sensor_Info*, decltype(destroy)> infos(
        OH_Sensor_CreateInfos(allocated), destroy);
    if (!infos) {
        return Result<std::vector<SensorInfo>>::Failure({ErrorCode::RESOURCE_EXHAUSTED});
    }
    status = OH_Sensor_GetInfos(infos.get(), &count);
    if (status != SENSOR_SUCCESS || count > allocated) {
        return Result<std::vector<SensorInfo>>::Failure(HarmonyError(status));
    }

    bool hasGravity = false;
    bool hasLinear  = false;
    for (std::uint32_t index = 0; index < count; ++index) {
        auto*       native = infos.get()[index];
        Sensor_Type type   = SENSOR_TYPE_ACCELEROMETER;
        if (OH_SensorInfo_GetType(native, &type) != SENSOR_SUCCESS) {
            continue;
        }
        hasGravity |= type == SENSOR_TYPE_GRAVITY;
        hasLinear |= type == static_cast<Sensor_Type>(258);
        const auto kind = MapKind(type);
        if (kind == Kind::CUSTOM ||
            std::ranges::find(sensors, kind, &SensorInfo::kind_) != sensors.end()) {
            continue;
        }

        SensorInfo info;
        info.kind_       = kind;
        info.id_         = "harmonyos:" + std::to_string(type);
        info.is_default_ = true;
        std::array<char, 256> name{};
        std::uint32_t         length = name.size() - 1;
        const auto            named  = OH_SensorInfo_GetName(native, name.data(), &length);
        info.description_            = named == SENSOR_SUCCESS ? name.data() : "HarmonyOS sensor";
        std::int64_t minimum         = 0;
        std::int64_t maximum         = 0;
        if (OH_SensorInfo_GetMinSamplingInterval(native, &minimum) == SENSOR_SUCCESS &&
            OH_SensorInfo_GetMaxSamplingInterval(native, &maximum) == SENSOR_SUCCESS &&
            minimum > 0 && maximum >= minimum) {
            info.rates_.push_back({1e9 / maximum, 1e9 / minimum, 0.0});
        }
        if (kind == Kind::ROTATION) {
            info.features_.push_back(Feature::ROTATION_Z);
        }
        if (kind == Kind::MAGNETOMETER) {
            info.features_.push_back(Feature::GEO_VALUES);
        }
        sensors.push_back(std::move(info));
    }
    if (hasGravity && hasLinear) {
        const auto accelerometer =
            std::ranges::find(sensors, Kind::ACCELEROMETER, &SensorInfo::kind_);
        if (accelerometer != sensors.end()) {
            accelerometer->features_.push_back(Feature::ACCELERATION_MODE);
        }
    }
    return Result<std::vector<SensorInfo>>::Success(std::move(sensors));
}

/**
 * @brief Opens a service subscription at the requested cadence.
 * @param info Endpoint from HarmonyOS discovery.
 * @param options Requested sampling configuration.
 * @return Open callback reader or a service error.
 */
Result<std::unique_ptr<Reader>> OpenPlatform(const SensorInfo& info, const Options& options) {
    std::optional<Sensor_Type> selected;
    for (auto candidate :
         {SENSOR_TYPE_ACCELEROMETER,
          SENSOR_TYPE_GYROSCOPE,
          SENSOR_TYPE_AMBIENT_LIGHT,
          SENSOR_TYPE_MAGNETIC_FIELD,
          SENSOR_TYPE_BAROMETER,
          SENSOR_TYPE_PROXIMITY,
          SENSOR_TYPE_ORIENTATION}) {
        if (info.id_ == "harmonyos:" + std::to_string(candidate) &&
            info.kind_ == MapKind(candidate)) {
            selected = candidate;
            break;
        }
    }
    if (!selected) {
        return OpenResult::Failure({ErrorCode::INVALID_ARGUMENT});
    }
    auto type = *selected;
    if (options.acceleration_ == AccelerationMode::GRAVITY) {
        type = SENSOR_TYPE_GRAVITY;
    } else if (options.acceleration_ == AccelerationMode::USER) {
        type = static_cast<Sensor_Type>(258);
    }

    double rate = options.rate_hz_ > 0.0 ? options.rate_hz_ : 20.0;
    if (!info.rates_.empty()) {
        const auto& range = info.rates_.front();
        if (options.rate_hz_ > 0.0 && (rate < range.minimum_ || rate > range.maximum_)) {
            return OpenResult::Failure({ErrorCode::UNSUPPORTED_FEATURE});
        }
        rate = std::clamp(rate, range.minimum_, range.maximum_);
    }
    if (rate < 0.000001) {
        return OpenResult::Failure({ErrorCode::UNSUPPORTED_FEATURE});
    }

    auto       reader  = std::make_unique<HarmonyReader>(type, options.buffer_size_);
    const auto started = reader->Start(static_cast<std::int64_t>(std::round(1e9 / rate)));
    if (!started) {
        return OpenResult::Failure(started.GetError());
    }
    return OpenResult::Success(std::move(reader));
}

}  // namespace XOS::Sensors::Detail
