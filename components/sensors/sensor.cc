/**
 * @file sensor.cc
 * @brief Manages sensor sessions and validates samples before publishing them.
 */

#include "sensor.h"
#include "thread-model.h"
#include "validation.h"

#include <algorithm>
#include <cmath>
#include <new>
#include <utility>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#elif defined(__wasi__)
#include <poll.h>
#elif !defined(XOS_SENSORS_NO_THREADS)
#include <thread>
#endif

namespace XOS::Sensors {
namespace {

/**
 * @brief Checks whether an angle can be applied without resampling the device axes.
 * @param degrees Angle in degrees.
 * @return True for quarter turns.
 */
bool IsOrientationAngle(int degrees) noexcept {
    return degrees % 90 == 0;
}

/**
 * @brief Adds capabilities implemented above the individual platform providers.
 * @param info Descriptor to extend.
 */
void AddSessionFeatures(SensorInfo& info) {
    for (auto feature : {Feature::BUFFERING, Feature::SKIP_DUPLICATES}) {
        if (!info.Supports(feature)) {
            info.features_.push_back(feature);
        }
    }
    if ((info.kind_ == Kind::ACCELEROMETER || info.kind_ == Kind::GYROSCOPE ||
         info.kind_ == Kind::MAGNETOMETER) &&
        !info.Supports(Feature::AXES_ORIENTATION)) {
        info.features_.push_back(Feature::AXES_ORIENTATION);
    }
    if (info.kind_ == Kind::TILT && !info.Supports(Feature::TILT_CALIBRATION)) {
        info.features_.push_back(Feature::TILT_CALIBRATION);
    }
}

/**
 * @brief Finds the requested endpoint, preferring a provider-designated default.
 * @param entries Discovered endpoint descriptors.
 * @param kind Sensor kind to locate.
 * @param type Optional application-defined type.
 * @param identifier Optional exact endpoint identifier.
 * @return Pointer into the supplied catalog, or null when no endpoint matches.
 */
SensorInfo* FindSensor(
    std::vector<SensorInfo>& entries,
    Kind                     kind,
    std::string_view         type,
    std::string_view         identifier) noexcept {
    SensorInfo* selected = nullptr;
    for (auto& item : entries) {
        if (item.kind_ != kind || (!type.empty() && type != item.type_) ||
            (!identifier.empty() && identifier != item.id_)) {
            continue;
        }
        if (item.is_default_ || !identifier.empty()) {
            return &item;
        }
        if (selected == nullptr) {
            selected = &item;
        }
    }
    return selected;
}

/**
 * @brief Checks the supported sample representation and finite numeric ranges.
 * @param kind Type of sensor producing the sample.
 * @param reading Measurement supplied by a provider.
 * @return True if the measurement can be used.
 */
bool IsValidReading(Kind kind, const Reading& reading) noexcept {
    const auto& sample        = reading.value_;
    const auto  validOptional = [](const std::optional<double>& value) {
        return !value || std::isfinite(*value);
    };
    const auto validCalibration = [](const std::optional<double>& value) {
        return !value || (*value >= 0.0 && *value <= 1.0);
    };

    if (reading.timestamp_.count() < 0 || !validCalibration(reading.calibration_)) {
        return false;
    }

    switch (kind) {
    case Kind::ACCELEROMETER:
    case Kind::GYROSCOPE:
    case Kind::MAGNETOMETER:
    case Kind::ROTATION:
    case Kind::TILT:          {
        const auto* value = std::get_if<Vector>(&sample);
        return value != nullptr && std::isfinite(value->x_) && std::isfinite(value->y_) &&
               std::isfinite(value->z_);
    }
    case Kind::LIGHT:
    case Kind::AMBIENT_TEMPERATURE: {
        const auto* value = std::get_if<double>(&sample);
        return value != nullptr && std::isfinite(*value) && (kind != Kind::LIGHT || *value >= 0.0);
    }
    case Kind::COMPASS: {
        const auto* value = std::get_if<Compass>(&sample);
        return value != nullptr && value->azimuth_ >= 0.0 && value->azimuth_ < 360.0 &&
               validCalibration(value->calibration_);
    }
    case Kind::PRESSURE: {
        const auto* value = std::get_if<Pressure>(&sample);
        return value != nullptr && std::isfinite(value->pascals_) && value->pascals_ > 0.0 &&
               validOptional(value->temperature_);
    }
    case Kind::HUMIDITY: {
        const auto* value = std::get_if<Humidity>(&sample);
        return value != nullptr && value->relative_ >= 0.0 && value->relative_ <= 100.0 &&
               (!value->absolute_ ||
                (std::isfinite(*value->absolute_) && *value->absolute_ >= 0.0));
    }
    case Kind::AMBIENT_LIGHT: {
        const auto* value = std::get_if<LightLevel>(&sample);
        return value != nullptr && *value >= LightLevel::UNDEFINED && *value <= LightLevel::SUNNY;
    }
    case Kind::ORIENTATION: {
        const auto* value = std::get_if<Orientation>(&sample);
        return value != nullptr && *value >= Orientation::UNDEFINED &&
               *value <= Orientation::FACE_DOWN;
    }
    case Kind::PROXIMITY: return std::holds_alternative<bool>(sample);
    case Kind::CUSTOM:    {
        const auto* value = std::get_if<std::vector<double>>(&sample);
        return value != nullptr &&
               std::ranges::all_of(*value, [](double item) { return std::isfinite(item); });
    }
    }
    return false;
}

/**
 * @brief Changes the X and Y basis to match a display turned about Z.
 * @param sample Valid vector sample.
 * @param angle Display rotation in degrees, a multiple of 90.
 */
void RemapAxes(Sample& sample, int angle) noexcept {
    auto* value = std::get_if<Vector>(&sample);
    if (value == nullptr) {
        return;
    }

    const int    turns = (angle % 360 + 360) % 360;
    const Vector input = *value;
    switch (turns) {
    case 90:  *value = {input.y_, -input.x_, input.z_}; break;
    case 180: *value = {-input.x_, -input.y_, input.z_}; break;
    case 270: *value = {-input.y_, input.x_, input.z_}; break;
    default:  break;
    }
}

/**
 * @brief Yields the caller while waiting for a provider to produce a sample.
 * @param duration Positive wait time in milliseconds.
 * @return False if the target provides no blocking primitive.
 */
bool Wait(std::chrono::milliseconds duration) {
#ifdef __EMSCRIPTEN__
    emscripten_sleep(static_cast<unsigned>(duration.count()));
    return true;
#elif defined(__wasi__)
    return poll(nullptr, 0, static_cast<int>(duration.count())) >= 0;
#elif !defined(XOS_SENSORS_NO_THREADS)
    std::this_thread::sleep_for(duration);
    return true;
#else
    static_cast<void>(duration);
    return false;
#endif
}

/**
 * @brief Marks samples that may be retried while the current device remains open.
 * @param error Sensor failure.
 * @return True if resuming polling is permitted.
 */
bool IsRecoverable(const Error& error) noexcept {
    return error.CanRetryRead() || error.code_ == ErrorCode::RESOURCE_EXHAUSTED ||
           error.code_ == ErrorCode::CALLBACK_FAILED;
}

}  // namespace

/**
 * @brief Discovers endpoints and publishes the common session capabilities.
 * @param backend Provider to query.
 * @return Current discovery snapshot or a typed failure.
 */
Result<std::vector<SensorInfo>> ListSensors(const Backend& backend) {
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    try {
#endif
        auto result = backend.Discover();
        if (result) {
            for (auto& info : result.GetValue()) {
                AddSessionFeatures(info);
            }
        }
        return result;
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    } catch (const std::bad_alloc&) {
        return Result<std::vector<SensorInfo>>::Failure({ErrorCode::RESOURCE_EXHAUSTED});
    } catch (...) {
        return Result<std::vector<SensorInfo>>::Failure({ErrorCode::DEVICE_ERROR});
    }
#endif
}

/**
 * @brief Tests the catalog without opening or subscribing to a device.
 * @param kind Built-in sensor kind to check.
 * @param backend Provider to query.
 * @return Whether the endpoint is advertised, or a discovery error.
 */
Result<bool> HasSensor(Kind kind, const Backend& backend) {
    auto info = GetSensorInfo(kind, backend);
    if (info || info.GetError().code_ == ErrorCode::NOT_FOUND) {
        return Result<bool>::Success(static_cast<bool>(info));
    }
    return Result<bool>::Failure(info.GetError());
}

/**
 * @brief Returns the default endpoint using the same selection rule as Sensor::Start.
 * @param kind Built-in sensor kind to locate.
 * @param backend Provider to query.
 * @return Owned descriptor, or a discovery or selection error.
 */
Result<SensorInfo> GetSensorInfo(Kind kind, const Backend& backend) {
    if (kind < Kind::ACCELEROMETER || kind >= Kind::CUSTOM) {
        return Result<SensorInfo>::Failure({ErrorCode::INVALID_ARGUMENT});
    }

    auto catalog = ListSensors(backend);
    if (!catalog) {
        return Result<SensorInfo>::Failure(catalog.GetError());
    }

    auto* info = FindSensor(catalog.GetValue(), kind, {}, {});
    if (info == nullptr) {
        return Result<SensorInfo>::Failure({ErrorCode::NOT_FOUND});
    }
    return Result<SensorInfo>::Success(std::move(*info));
}

/**
 * @brief Verifies read access and sample delivery with a temporary session.
 * @param kind Built-in sensor kind to check.
 * @param timeout Maximum wait for a new sample.
 * @param options Requested configuration to verify.
 * @return Success or an access, setup or delivery error.
 */
Result<void> CheckSensor(Kind kind, std::chrono::milliseconds timeout, const Options& options) {
    const auto sample = ReadSensor(kind, timeout, options);
    return sample ? Result<void>::Success() : Result<void>::Failure(sample.GetError());
}

/**
 * @brief Opens a temporary session and reads one sample.
 * @param kind Kind of default sensor to open.
 * @param timeout Maximum sample wait.
 * @param options Requested session settings.
 * @return Owned reading or the discovery, setup or reading error.
 */
Result<Reading> ReadSensor(Kind kind, std::chrono::milliseconds timeout, const Options& options) {
    if (!Detail::IsValidTimeout(timeout)) {
        return Result<Reading>::Failure({ErrorCode::INVALID_ARGUMENT});
    }
    Sensor     sensor(kind);
    const auto started = sensor.Start(options);
    if (!started) {
        return Result<Reading>::Failure(started.GetError());
    }
    return sensor.Read(timeout);
}

/**
 * @brief Stores the requested kind and provider without accessing hardware.
 * @param kind Kind of sensor to open.
 * @param backend Provider borrowed by this session.
 */
Sensor::Sensor(Kind kind, const Backend& backend) noexcept : kind_(kind), backend_(backend) {
}

/**
 * @brief Closes the native reader on the owner thread.
 */
Sensor::~Sensor() = default;

/**
 * @brief Opens a built-in sensor.
 * @param options Requested session settings.
 * @param identifier Optional exact identifier.
 * @return Success or a selection or setup failure.
 */
Result<void> Sensor::Start(const Options& options, std::string_view identifier) {
    if (kind_ == Kind::CUSTOM) {
        return Result<void>::Failure({ErrorCode::INVALID_ARGUMENT});
    }
    return Open({}, options, identifier);
}

/**
 * @brief Opens one registered application-defined type.
 * @param type Custom sensor type name.
 * @param options Requested session settings.
 * @param identifier Optional exact identifier.
 * @return Success or a selection or setup failure.
 */
Result<void>
Sensor::StartCustom(std::string_view type, const Options& options, std::string_view identifier) {
    if (kind_ != Kind::CUSTOM || type.empty()) {
        return Result<void>::Failure({ErrorCode::INVALID_ARGUMENT});
    }
    return Open(type, options, identifier);
}

/**
 * @brief Performs validated discovery and opens a single endpoint.
 * @param type Custom type name, empty for built-in types.
 * @param options Requested settings for the stream.
 * @param identifier Optional exact identifier.
 * @return Success or a typed error with the existing state preserved.
 */
Result<void>
Sensor::Open(std::string_view type, const Options& options, std::string_view identifier) {
    if (reader_ || in_callback_) {
        return Result<void>::Failure({ErrorCode::BUSY});
    }
    if (!Detail::IsValidConfiguration(kind_, options)) {
        return Result<void>::Failure({ErrorCode::INVALID_ARGUMENT});
    }

    auto catalog = ListSensors(backend_);
    if (!catalog) {
        return Result<void>::Failure(catalog.GetError());
    }

    auto* selected = FindSensor(catalog.GetValue(), kind_, type, identifier);
    if (selected == nullptr) {
        return Result<void>::Failure({ErrorCode::NOT_FOUND});
    }

    if ((options.axes_ != Axes::DEVICE && !selected->Supports(Feature::AXES_ORIENTATION)) ||
        (options.always_on_ && !selected->Supports(Feature::ALWAYS_ON)) ||
        (options.geo_values_ && !selected->Supports(Feature::GEO_VALUES)) ||
        (options.acceleration_ != AccelerationMode::COMBINED &&
         !selected->Supports(Feature::ACCELERATION_MODE)) ||
        (options.output_range_ && selected->output_ranges_.empty())) {
        return Result<void>::Failure({ErrorCode::UNSUPPORTED_FEATURE});
    }
    if (options.output_range_ && *options.output_range_ >= selected->output_ranges_.size()) {
        return Result<void>::Failure({ErrorCode::INVALID_ARGUMENT});
    }

#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    try {
#endif
        // Keep common processing out of the native provider's settings.
        auto nativeOptions             = options;
        nativeOptions.axes_            = Axes::DEVICE;
        nativeOptions.skip_duplicates_ = false;
        auto opened                    = backend_.Open(*selected, nativeOptions);
        if (!opened) {
            return Result<void>::Failure(opened.GetError());
        }
        if (!opened.GetValue()) {
            return Result<void>::Failure({ErrorCode::DEVICE_ERROR});
        }

        options_ = options;
        info_    = std::move(*selected);
        reader_  = std::move(opened).GetValue();
        deferred_error_.reset();
        return Result<void>::Success();
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    } catch (const std::bad_alloc&) {
        return Result<void>::Failure({ErrorCode::RESOURCE_EXHAUSTED});
    } catch (...) {
        return Result<void>::Failure({ErrorCode::DEVICE_ERROR});
    }
#endif
}

/**
 * @brief Releases the native stream and clears all sample state.
 */
void Sensor::Stop() noexcept {
    reader_.reset();
    info_.reset();
    latest_.reset();
    raw_tilt_.reset();
    deferred_error_.reset();
    zero_tilt_ = {};
}

/**
 * @brief Checks whether a stream is open.
 * @return True for an active reader.
 */
bool Sensor::IsRunning() const noexcept {
    return reader_ != nullptr;
}

/**
 * @brief Borrows the descriptor of the current stream.
 * @return Descriptor valid until the stream closes, or null.
 */
const SensorInfo* Sensor::GetInfo() const noexcept {
    return info_ ? &*info_ : nullptr;
}

/**
 * @brief Borrows the most recently accepted sample.
 * @return Reading valid until replacement or stream close, or null.
 */
const Reading* Sensor::GetLatest() const noexcept {
    return latest_ ? &*latest_ : nullptr;
}

/**
 * @brief Installs or clears the predicate for new readings.
 * @param filter New callback. An empty callback accepts all readings.
 * @return Success or the reason the filter could not be changed.
 */
Result<void> Sensor::SetFilter(const Callback& filter) {
    if (in_callback_) {
        return Result<void>::Failure({ErrorCode::BUSY});
    }
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    try {
#endif
        filter_ = filter;
        return Result<void>::Success();
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    } catch (const std::bad_alloc&) {
        return Result<void>::Failure({ErrorCode::RESOURCE_EXHAUSTED});
    } catch (...) {
        return Result<void>::Failure({ErrorCode::CALLBACK_FAILED});
    }
#endif
}

/**
 * @brief Changes the application-supplied display rotation.
 * @param degrees Display rotation in degrees counterclockwise.
 * @return Success or an invalid configuration or inactive stream error.
 */
Result<void> Sensor::SetDisplayOrientation(int degrees) {
    if (in_callback_) {
        return Result<void>::Failure({ErrorCode::BUSY});
    }
    if (!reader_) {
        return Result<void>::Failure({ErrorCode::NOT_RUNNING});
    }
    if (!IsOrientationAngle(degrees) || options_.axes_ != Axes::AUTOMATIC) {
        return Result<void>::Failure({ErrorCode::INVALID_ARGUMENT});
    }

    // A reading in the former coordinate frame cannot serve as the duplicate baseline.
    const int normalized = (degrees % 360 + 360) % 360;
    if (normalized != (options_.orientation_degrees_ % 360 + 360) % 360) {
        latest_.reset();
    }
    options_.orientation_degrees_ = normalized;
    return Result<void>::Success();
}

/**
 * @brief Records the latest uncalibrated tilt as the new zero.
 * @return Success or the reason tilt cannot yet be calibrated.
 */
Result<void> Sensor::CalibrateTilt() {
    if (in_callback_) {
        return Result<void>::Failure({ErrorCode::BUSY});
    }
    if (!reader_) {
        return Result<void>::Failure({ErrorCode::NOT_RUNNING});
    }
    if (kind_ != Kind::TILT) {
        return Result<void>::Failure({ErrorCode::UNSUPPORTED_FEATURE});
    }
    if (!raw_tilt_) {
        return Result<void>::Failure({ErrorCode::BUSY});
    }

    zero_tilt_ = *raw_tilt_;
    latest_.reset();
    return Result<void>::Success();
}

/**
 * @brief Reports a saved diagnostic or retrieves the next available reading.
 * @return A reading, an empty result, or a typed failure.
 */
Result<std::optional<Reading>> Sensor::Poll() {
    bool consumed = false;
    return PollOne(consumed);
}

/**
 * @brief Retrieves, validates, transforms and publishes one available reading.
 * @param consumed Set if the provider produced a sample.
 * @return A reading, an empty result, or a typed failure.
 */
Result<std::optional<Reading>> Sensor::PollOne(bool& consumed) {
    using PollResult = Result<std::optional<Reading>>;
    consumed         = false;
    if (in_callback_) {
        return PollResult::Failure({ErrorCode::BUSY});
    }
    if (deferred_error_) {
        return PollResult::Failure(*std::exchange(deferred_error_, std::nullopt));
    }
    if (!reader_) {
        return PollResult::Failure({ErrorCode::NOT_RUNNING});
    }

#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    try {
#endif
        auto result = reader_->Poll();
        if (!result) {
            if (!IsRecoverable(result.GetError())) {
                Stop();
            }
            return result;
        }
        if (!result.GetValue()) {
            return result;
        }

        consumed      = true;
        auto& reading = *result.GetValue();
        if (!IsValidReading(kind_, reading)) {
            return PollResult::Failure({ErrorCode::INVALID_READING});
        }
        if (reading.timestamp_.count() == 0) {
            reading.timestamp_ = std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now().time_since_epoch());
        }

        if (kind_ == Kind::TILT) {
            auto& tilt = std::get<Vector>(reading.value_);
            // Reduce angles before subtraction to keep even large finite inputs bounded.
            raw_tilt_ = Vector{std::remainder(tilt.x_, 360.0), std::remainder(tilt.y_, 360.0), 0.0};
            tilt      = {
                std::remainder(raw_tilt_->x_ - zero_tilt_.x_, 360.0),
                std::remainder(raw_tilt_->y_ - zero_tilt_.y_, 360.0),
                0.0};
        }
        if (options_.axes_ != Axes::DEVICE) {
            RemapAxes(reading.value_, options_.orientation_degrees_);
        }
        if (options_.skip_duplicates_ && latest_ && latest_->value_ == reading.value_ &&
            latest_->calibration_ == reading.calibration_) {
            return PollResult::Success(std::nullopt);
        }

        if (filter_) {
            in_callback_ = true;
            bool accept  = false;
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
            try {
#endif
                accept = filter_(reading);
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
            } catch (...) {
                in_callback_ = false;
                return PollResult::Failure({ErrorCode::CALLBACK_FAILED});
            }
#endif
            in_callback_ = false;
            if (!reader_) {
                return PollResult::Failure({ErrorCode::CANCELLED});
            }
            if (!accept) {
                return PollResult::Success(std::nullopt);
            }
        }
        // Copy first so a failed allocation leaves the previous reading intact.
        Reading accepted = reading;
        latest_.emplace(std::move(accepted));
        return result;
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    } catch (const std::bad_alloc&) {
        return PollResult::Failure({ErrorCode::RESOURCE_EXHAUSTED});
    } catch (...) {
        Stop();
        return PollResult::Failure({ErrorCode::DEVICE_ERROR});
    }
#endif
}

/**
 * @brief Waits until a new sample arrives while bounding idle polling.
 * @param timeout Maximum time to wait for a new sample.
 * @return A reading or the polling or timeout error.
 */
Result<Reading> Sensor::Read(std::chrono::milliseconds timeout) {
    if (!Detail::IsValidTimeout(timeout)) {
        return Result<Reading>::Failure({ErrorCode::INVALID_ARGUMENT});
    }
    if (in_callback_) {
        return Result<Reading>::Failure({ErrorCode::BUSY});
    }

    const auto deadline = std::chrono::steady_clock::now() + timeout;
    Error      lastError{ErrorCode::TIMEOUT};
    for (;;) {
        auto sample = Poll();
        if (!sample) {
            lastError = sample.GetError();
            if (!lastError.CanRetryRead()) {
                return Result<Reading>::Failure(lastError);
            }
        } else if (sample.GetValue()) {
            return Result<Reading>::Success(std::move(*sample.GetValue()));
        }
        const auto remaining = deadline - std::chrono::steady_clock::now();
        if (remaining <= std::chrono::steady_clock::duration::zero()) {
            break;
        }

        /*
         * Bound idle polling and avoid spinning on targets without a wait primitive.
         */
        if (!Wait(std::min(
                std::chrono::ceil<std::chrono::milliseconds>(remaining),
                std::chrono::milliseconds(5)))) {
            return Result<Reading>::Failure({ErrorCode::UNSUPPORTED_FEATURE});
        }
    }
    return Result<Reading>::Failure(lastError);
}

/**
 * @brief Collects the first new sample and then consumes already pending samples.
 * @param timeout Maximum wait for the first sample.
 * @return A bounded batch or a reading or allocation error.
 */
Result<std::vector<Reading>> Sensor::ReadBatch(std::chrono::milliseconds timeout) {
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    try {
#endif
        std::vector<Reading> readings;
        readings.reserve(options_.buffer_size_);
        auto first = Read(timeout);
        if (!first) {
            return Result<std::vector<Reading>>::Failure(first.GetError());
        }
        readings.push_back(std::move(first).GetValue());

        // Scan a bounded number of provider samples, including filtered ones.
        for (std::size_t scanned = 1; scanned < options_.buffer_size_; ++scanned) {
            bool consumed = false;
            auto next     = PollOne(consumed);
            if (!next) {
                deferred_error_ = next.GetError();
                break;
            }
            if (!consumed) {
                break;
            }
            if (next.GetValue()) {
                readings.push_back(std::move(*next.GetValue()));
            }
        }
        return Result<std::vector<Reading>>::Success(std::move(readings));
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    } catch (const std::bad_alloc&) {
        return Result<std::vector<Reading>>::Failure({ErrorCode::RESOURCE_EXHAUSTED});
    }
#endif
}

/**
 * @brief Runs the read loop and guards the application callback against exceptions.
 * @param handler Callback returning true to continue.
 * @param timeout Maximum wait between accepted readings.
 * @return Success when the caller ends the loop, or a typed error.
 */
Result<void> Sensor::Watch(const Callback& handler, std::chrono::milliseconds timeout) {
    if (!handler) {
        return Result<void>::Failure({ErrorCode::INVALID_ARGUMENT});
    }

    for (;;) {
        auto reading = Read(timeout);
        if (!reading) {
            return Result<void>::Failure(reading.GetError());
        }
        in_callback_      = true;
        bool keepWatching = false;
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
        try {
#endif
            keepWatching = handler(reading.GetValue());
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
        } catch (...) {
            in_callback_ = false;
            return Result<void>::Failure({ErrorCode::CALLBACK_FAILED});
        }
#endif
        in_callback_ = false;
        if (!keepWatching || !reader_) {
            return Result<void>::Success();
        }
    }
}

}  // namespace XOS::Sensors
