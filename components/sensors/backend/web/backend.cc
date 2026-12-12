/**
 * @file backend.cc
 * @brief Bridges WebAssembly to browser Generic Sensor interfaces.
 */

#include "../platform.h"
#include "../conversion.h"

#include <emscripten.h>

#include <array>
#include <cmath>
#include <utility>

namespace XOS::Sensors::Detail {
namespace {

using Pending = Result<std::optional<Reading>>;

// clang-format off
/**
 * @brief Checks if a browser constructor is available without requesting permission.
 * @param name Generic Sensor constructor name.
 * @return One if exposed in a secure browser context, zero otherwise.
 */
EM_JS(int, XosWebSensorAvailable, (const char* name), {
    try {
        return globalThis.isSecureContext && typeof globalThis[UTF8ToString(name)] === 'function'
            ? 1 : 0;
    } catch (error) {
        return 0;
    }
});

/**
 * @brief Creates and starts a browser sensor, retaining a bounded FIFO of samples in JavaScript.
 * @param name Browser constructor to use.
 * @param rate Desired cadence, zero for the browser default.
 * @param capacity Maximum queued samples.
 * @return A positive handle or a negative synchronous error category.
 */
EM_JS(int, XosWebSensorOpen, (const char* name, double rate, unsigned capacity), {
    const kind      = UTF8ToString(name);
    const translate = (error) => {
        if (!error) {
            return -5;
        }
        if (error.name === 'NotAllowedError' || error.name === 'SecurityError') {
            return -1;
        }
        if (error.name === 'NotReadableError' || error.name === 'NotFoundError') {
            return -2;
        }
        if (error.name === 'NotSupportedError') {
            return -3;
        }
        if (error.name === 'TypeError' || error.name === 'RangeError') {
            return -4;
        }
        return -5;
    };

    let sensor;
    try {
        const constructor = globalThis[kind];
        if (!globalThis.isSecureContext || typeof constructor !== 'function') {
            return -3;
        }
        const registry = Module['xosSensors'] ||= {streams : new Map(), next : 1};
        if (registry.next >= 2147483647) {
            if (registry.streams.size !== 0) {
                return -6;
            }
            registry.next = 1;
        }
        sensor           = new constructor(rate > 0 ? {frequency : rate} : {});
        const stream     = {sensor, samples : new Array(capacity), first : 0, count : 0, error : 0};
        sensor.onreading = () => {
            const timestamp = sensor.timestamp ?? 0;
            let sample;
            if (kind === 'AbsoluteOrientationSensor' || kind === 'RelativeOrientationSensor') {
                const q = sensor.quaternion;
                if (q == null || q.length < 4) {
                    return;
                }
                sample = [ timestamp, q[0], q[1], q[2], q[3] ];
            } else if (kind === 'AmbientLightSensor') {
                sample = [ timestamp, sensor.illuminance ];
            } else if (kind === 'ProximitySensor') {
                sample =
                    [ timestamp, typeof sensor.near === 'boolean' ? Number(sensor.near) : NaN ];
            } else {
                sample = [ timestamp, sensor.x, sensor.y, sensor.z ];
            }

            if (stream.count === capacity) {
                stream.first = (stream.first + 1) % capacity;
                --stream.count;
            }
            stream.samples[(stream.first + stream.count) % capacity] = sample;
            ++stream.count;
        };
        sensor.onerror = (event) => {
            stream.error ||= translate(event.error);
        };
        sensor.start();

        const id = registry.next++;
        registry.streams.set(id, stream);
        return id;
    } catch (error) {
        if (sensor) {
            sensor.onreading = null;
            sensor.onerror   = null;
            try {
                sensor.stop();
            } catch (ignored) {
                // The constructor or start already reported the actionable error.
            }
        }
        return translate(error);
    }
});

/**
 * @brief Transfers one queued browser reading into the WebAssembly address space.
 * @param id Stream handle.
 * @param output Storage for timestamp and up to four sample components.
 * @return One for a sample, zero when empty, or a negative error.
 */
EM_JS(int, XosWebSensorPoll, (int id, double* output), {
    const stream = Module['xosSensors']?.streams.get(id);
    if (!stream) {
        return -2;
    }
    if (stream.error !== 0 || stream.count === 0) {
        return stream.error;
    }
    const values                 = stream.samples[stream.first];
    stream.samples[stream.first] = undefined;
    stream.first                 = (stream.first + 1) % stream.samples.length;
    --stream.count;
    const index = Number(output) / Float64Array.BYTES_PER_ELEMENT;
    for (let i = 0; i < values.length; ++i) {
        HEAPF64[index + i] = typeof values[i] === 'number' ? values[i] : NaN;
    }
    return 1;
});

/**
 * @brief Releases an open browser sensor and its callback state.
 * @param id Stream identifier returned by XosWebSensorOpen.
 */
EM_JS(void, XosWebSensorClose, (int id), {
    const streams = Module['xosSensors']?.streams;
    const stream  = streams             ?.get(id);
    if (!stream) {
        return;
    }
    streams.delete(id);
    stream.sensor.onreading = null;
    stream.sensor.onerror   = null;
    try {
        stream.sensor.stop();
    } catch (error) {
        // The stream is already unreachable by the application.
    }
});

// clang-format on

/**
 * @brief Lists the browser constructor names and the sensor kinds they produce.
 */
constexpr std::pair<Kind, const char*> kBrowserTypes[] = {
    {Kind::ACCELEROMETER,             "Accelerometer"},
    {    Kind::GYROSCOPE,                 "Gyroscope"},
    { Kind::MAGNETOMETER,              "Magnetometer"},
    {        Kind::LIGHT,        "AmbientLightSensor"},
    {    Kind::PROXIMITY,           "ProximitySensor"},
    {     Kind::ROTATION, "AbsoluteOrientationSensor"},
    {     Kind::ROTATION, "RelativeOrientationSensor"},
};

/**
 * @brief Translates the private browser diagnostic numbers.
 * @param code Negative number from the JavaScript bridge.
 * @param opening Whether hardware has previously produced a reading.
 * @return Portable failure category with the bridge diagnostic retained.
 */
Error WebError(int code, bool opening) noexcept {
    switch (code) {
    case -1: return {ErrorCode::PERMISSION_DENIED, code};
    case -2: return {opening ? ErrorCode::NOT_FOUND : ErrorCode::DISCONNECTED, code};
    case -3: return {ErrorCode::UNSUPPORTED_FEATURE, code};
    case -4: return {ErrorCode::INVALID_ARGUMENT, code};
    case -6: return {ErrorCode::RESOURCE_EXHAUSTED, code};
    default: return {ErrorCode::DEVICE_ERROR, code};
    }
}

/**
 * @brief Owns the browser-side stream handle and translates its numeric readings.
 */
class BrowserReader final : public Reader {
public:

    /**
     * @brief Creates an unopened reader for one browser sensor.
     * @param kind Public reading kind.
     * @param hasHeading True for an absolute-attitude endpoint.
     */
    BrowserReader(Kind kind, bool hasHeading) noexcept : kind_(kind), has_heading_(hasHeading) {
    }

    /**
     * @brief Drops the browser's reference to the native stream.
     */
    ~BrowserReader() override {
        if (id_ > 0) {
            XosWebSensorClose(id_);
        }
    }

    /**
     * @brief Registers a Generic Sensor instance with JavaScript.
     * @param name Constructor to open.
     * @param options Sampling frequency and queue bound.
     * @return Success or an immediate browser exception translated to an error.
     */
    Result<void> Start(const char* name, const Options& options) {
        id_ = XosWebSensorOpen(name, options.rate_hz_, static_cast<unsigned>(options.buffer_size_));
        return id_ > 0 ? Result<void>::Success() : Result<void>::Failure(WebError(id_, true));
    }

    /**
     * @brief Returns one queued reading and scales the result to API units.
     * @return Reading, pending result or an asynchronous browser error.
     */
    Pending Poll() override {
        std::array<double, 5> values{};
        const int             status = XosWebSensorPoll(id_, values.data());
        if (status < 0) {
            return Pending::Failure(WebError(status, !has_reading_));
        }
        if (status == 0) {
            return Pending::Success(std::nullopt);
        }

        has_reading_ = true;
        Reading reading;
        if (values[0] >= 0.0 && values[0] < 9e15) {
            reading.timestamp_ =
                std::chrono::microseconds(static_cast<std::int64_t>(values[0] * 1000.0));
        }
        const auto x = values[1];
        const auto y = values[2];
        const auto z = values[3];
        switch (kind_) {
        case Kind::ACCELEROMETER: reading.value_ = Vector{x, y, z}; break;
        case Kind::GYROSCOPE:
            reading.value_ = Vector{x * kDegrees, y * kDegrees, z * kDegrees};
            break;
        case Kind::MAGNETOMETER: reading.value_ = Vector{x * 1e-6, y * 1e-6, z * 1e-6}; break;
        case Kind::LIGHT:        reading.value_ = x; break;
        case Kind::PROXIMITY:
            if (x != 0.0 && x != 1.0) {
                return Pending::Failure({ErrorCode::INVALID_READING});
            }
            reading.value_ = x != 0.0;
            break;
        case Kind::ROTATION: {
            auto rotation = RotationFromQuaternion(x, y, z, values[4]);
            if (!has_heading_) {
                rotation.z_ = 0.0;
            }
            reading.value_ = rotation;
            break;
        }
        default: return Pending::Failure({ErrorCode::INVALID_READING});
        }
        return Pending::Success(std::move(reading));
    }

private:

    /**
     * @brief Browser handle, kind and flags describing native and observed capabilities.
     */
    int  id_ = 0;
    Kind kind_;
    bool has_heading_;
    bool has_reading_ = false;
};

}  // namespace

/**
 * @brief Inspects the same constructor list used for discovery without creating a catalog.
 * @return True when a supported interface is currently exposed to this script.
 */
bool HasWebSensors() noexcept {
    for (const auto& type : kBrowserTypes) {
        if (XosWebSensorAvailable(type.second)) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Discovers browser-exposed sensor interfaces without reading device data.
 * @return Exposed endpoints or an unsupported browser error.
 */
Result<std::vector<SensorInfo>> DiscoverPlatform() {
    std::vector<SensorInfo> sensors;
    bool                    hasAbsolute = false;
    for (const auto& [kind, name] : kBrowserTypes) {
        if (!XosWebSensorAvailable(name)) {
            continue;
        }

        const std::string_view constructor(name);
        SensorInfo             info;
        info.kind_        = kind;
        info.id_          = std::string("web:") + name;
        info.description_ = name;
        info.is_default_  = constructor != "RelativeOrientationSensor" || !hasAbsolute;
        if (kind == Kind::ACCELEROMETER && XosWebSensorAvailable("GravitySensor") &&
            XosWebSensorAvailable("LinearAccelerationSensor")) {
            info.features_.push_back(Feature::ACCELERATION_MODE);
        }
        if (constructor == "AbsoluteOrientationSensor") {
            hasAbsolute = true;
            info.features_.push_back(Feature::ROTATION_Z);
        }
        sensors.push_back(std::move(info));
    }
    if (sensors.empty()) {
        return Result<std::vector<SensorInfo>>::Failure({ErrorCode::UNSUPPORTED_PLATFORM});
    }
    return Result<std::vector<SensorInfo>>::Success(std::move(sensors));
}

/**
 * @brief Opens an exposed Generic Sensor constructor.
 * @param info Descriptor matching a browser endpoint.
 * @param options Rate, buffer size and acceleration mode.
 * @return JavaScript-backed reader or permission or availability failure.
 */
Result<std::unique_ptr<Reader>> OpenPlatform(const SensorInfo& info, const Options& options) {
    if (!HasWebSensors()) {
        return Result<std::unique_ptr<Reader>>::Failure({ErrorCode::UNSUPPORTED_PLATFORM});
    }
    for (const auto& [kind, name] : kBrowserTypes) {
        if (info.kind_ != kind || info.id_ != std::string("web:") + name) {
            continue;
        }

        const char* constructor = name;
        if (options.acceleration_ == AccelerationMode::GRAVITY) {
            constructor = "GravitySensor";
        } else if (options.acceleration_ == AccelerationMode::USER) {
            constructor = "LinearAccelerationSensor";
        }
        auto reader = std::make_unique<BrowserReader>(kind, info.Supports(Feature::ROTATION_Z));
        const auto started = reader->Start(constructor, options);
        if (!started) {
            return Result<std::unique_ptr<Reader>>::Failure(started.GetError());
        }
        return Result<std::unique_ptr<Reader>>::Success(std::move(reader));
    }
    return Result<std::unique_ptr<Reader>>::Failure({ErrorCode::NOT_FOUND});
}

}  // namespace XOS::Sensors::Detail
