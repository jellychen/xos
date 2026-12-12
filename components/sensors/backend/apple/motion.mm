/**
 * @file motion.mm
 * @brief Provides mobile Apple Core Motion and barometric sensor readings.
 */

#include "motion.h"
#include "../conversion.h"
#include "../sample-queue.h"

#import <CoreMotion/CoreMotion.h>
#import <Foundation/Foundation.h>

#include <TargetConditionals.h>

#include <cmath>
#include <utility>

namespace XOS::Sensors::Detail {
namespace {

using Pending = Result<std::optional<Reading>>;

/**
 * @brief Endpoint identifier prefix for the mobile Apple target.
 */
#if TARGET_OS_VISION
constexpr std::string_view kPrefix = "visionos:";
#elif TARGET_OS_WATCH
constexpr std::string_view kPrefix = "watchos:";
#else
constexpr std::string_view kPrefix = "ios:";
#endif

/**
 * @brief Maps the Core Motion error domain without losing native diagnostics.
 * @param error Borrowed error received on the operation queue.
 * @return The portable error including the original code.
 */
Error AppleError(NSError* error) noexcept {
    if (![error.domain isEqualToString:CMErrorDomain]) {
        return {ErrorCode::DEVICE_ERROR, error.code};
    }
    switch (error.code) {
    case CMErrorMotionActivityNotAuthorized:
    case CMErrorMotionActivityNotEntitled:
    case CMErrorNotAuthorized:
    case CMErrorNotEntitled:                 return {ErrorCode::PERMISSION_DENIED, error.code};
    case CMErrorDeviceRequiresMovement:
    case CMErrorNilData:                     return {ErrorCode::BUSY, error.code};
    case CMErrorNotAvailable:                return {ErrorCode::DISCONNECTED, error.code};
    default:                                 return {ErrorCode::DEVICE_ERROR, error.code};
    }
}

/**
 * @brief Converts Core Motion acceleration to the library's proper acceleration convention.
 * @param value Core Motion X/Y/Z acceleration in g.
 * @return Acceleration in meters per second squared, positive Z when stationary face-up.
 */
Vector Acceleration(CMAcceleration value) noexcept {
    return {-value.x * kStandardGravity, -value.y * kStandardGravity, -value.z * kStandardGravity};
}

#if !TARGET_OS_VISION
/**
 * @brief Maps Core Motion magnetic calibration labels.
 * @param accuracy Calibration value supplied by device motion.
 * @return Optional quality on the common scale.
 */
std::optional<double> Calibration(CMMagneticFieldCalibrationAccuracy accuracy) noexcept {
    if (accuracy >= CMMagneticFieldCalibrationAccuracyLow &&
        accuracy <= CMMagneticFieldCalibrationAccuracyHigh) {
        return static_cast<double>(accuracy) / 2.0;
    }
    return std::nullopt;
}
#endif

/**
 * @brief Returns an attitude frame independent of the launch orientation.
 * @return True if a magnetic reference frame is advertised by Core Motion.
 */
bool HasHeading() noexcept {
#if TARGET_OS_VISION
    return false;
#else
    return ([CMMotionManager availableAttitudeReferenceFrames] &
            CMAttitudeReferenceFrameXMagneticNorthZVertical) != 0;
#endif
}

/**
 * @brief Queues a value or error from a Core Motion operation.
 * @param samples Bounded queue shared with the owner thread.
 * @param sample Source metadata, or nil when the call failed.
 * @param error Optional Core Motion error.
 * @param value Portable reading value.
 * @param calibration Optional magnetic quality.
 */
void Publish(
    const std::shared_ptr<SampleQueue>& samples,
    CMLogItem*                          sample,
    NSError*                            error,
    Sample                              value,
    std::optional<double>               calibration = std::nullopt) {
    if (error != nil) {
        samples->Fail(AppleError(error));
    } else if (sample != nil) {
        Reading    reading;
        const auto timestamp = sample.timestamp;
        if (timestamp >= 0.0 && timestamp < 9e12) {
            reading.timestamp_ =
                std::chrono::microseconds(static_cast<std::int64_t>(timestamp * 1000000.0));
        }
        reading.value_       = std::move(value);
        reading.calibration_ = calibration;
        samples->Push(std::move(reading));
    }
}

/**
 * @brief Owns the Apple sensor manager, delivery queue and callback sample buffer.
 */
class AppleReader final : public Reader {
public:

    /**
     * @brief Prepares a reader and its bounded delivery queue.
     * @param manager Core Motion manager for the session.
     * @param capacity Maximum retained samples.
     */
    AppleReader(CMMotionManager* manager, std::size_t capacity)
        : manager_(manager),
          operation_queue_([[NSOperationQueue alloc] init]),
          samples_(std::make_shared<SampleQueue>(capacity)) {
        operation_queue_.maxConcurrentOperationCount = 1;
    }

    /**
     * @brief Stops every update channel owned by this reader.
     */
    ~AppleReader() override {
        @autoreleasepool {
            [manager_ stopAccelerometerUpdates];
            [manager_ stopGyroUpdates];
            [manager_ stopDeviceMotionUpdates];
#if !TARGET_OS_VISION
            [manager_ stopMagnetometerUpdates];
            [altimeter_ stopRelativeAltitudeUpdates];
#endif
            [operation_queue_ cancelAllOperations];
        }
    }

    /**
     * @brief Starts the Core Motion service matching the selected quantity.
     * @param kind Public sensor kind.
     * @param options Requested cadence, acceleration mode and magnetic calibration.
     * @return Success if native updates were requested, or an argument or permission error.
     */
    Result<void> Start(Kind kind, const Options& options) {
        const auto   samples  = samples_;
        const double interval = options.rate_hz_ > 0.0 ? 1.0 / options.rate_hz_ : 1.0 / 60.0;
        if (interval < 0.001 || interval > 10.0) {
            return Result<void>::Failure({ErrorCode::UNSUPPORTED_FEATURE});
        }

        // Core Motion requires a usage string before accessing authorization-protected services.
        if ([[NSBundle mainBundle] objectForInfoDictionaryKey:@"NSMotionUsageDescription"] == nil) {
            return Result<void>::Failure({ErrorCode::PERMISSION_DENIED});
        }

        switch (kind) {
        case Kind::ACCELEROMETER: {
            if (options.acceleration_ != AccelerationMode::COMBINED) {
                StartDeviceMotion(kind, options.acceleration_, interval);
                break;
            }
            manager_.accelerometerUpdateInterval = interval;
            [manager_
                startAccelerometerUpdatesToQueue:operation_queue_
                                     withHandler:^(CMAccelerometerData* data, NSError* error) {
                                       Publish(
                                           samples,
                                           data,
                                           error,
                                           data != nil ? Acceleration(data.acceleration)
                                                       : Vector{});
                                     }];
            break;
        }
        case Kind::GYROSCOPE: {
            manager_.gyroUpdateInterval = interval;
            [manager_
                startGyroUpdatesToQueue:operation_queue_
                            withHandler:^(CMGyroData* data, NSError* error) {
                              if (data == nil) {
                                  Publish(samples, data, error, Vector{});
                                  return;
                              }
                              const auto rate = data.rotationRate;
                              Publish(
                                  samples,
                                  data,
                                  error,
                                  Vector{rate.x * kDegrees, rate.y * kDegrees, rate.z * kDegrees});
                            }];
            break;
        }
        case Kind::ROTATION: StartDeviceMotion(kind, options.acceleration_, interval); break;
#if !TARGET_OS_VISION
        case Kind::MAGNETOMETER: {
            if (options.geo_values_) {
                StartDeviceMotion(kind, options.acceleration_, interval);
                break;
            }
            manager_.magnetometerUpdateInterval = interval;
            [manager_
                startMagnetometerUpdatesToQueue:operation_queue_
                                    withHandler:^(CMMagnetometerData* data, NSError* error) {
                                      if (data == nil) {
                                          Publish(samples, data, error, Vector{});
                                          return;
                                      }
                                      const auto field = data.magneticField;
                                      Publish(
                                          samples,
                                          data,
                                          error,
                                          Vector{field.x * 1e-6, field.y * 1e-6, field.z * 1e-6});
                                    }];
            break;
        }
        case Kind::COMPASS:  StartDeviceMotion(kind, options.acceleration_, interval); break;
        case Kind::PRESSURE: {
            if (@available(iOS 11.0, watchOS 4.0, *)) {
                const auto authorization = [CMAltimeter authorizationStatus];
                if (authorization == CMAuthorizationStatusDenied ||
                    authorization == CMAuthorizationStatusRestricted) {
                    return Result<void>::Failure({ErrorCode::PERMISSION_DENIED, authorization});
                }
            }
            if (options.rate_hz_ != 0.0) {
                return Result<void>::Failure({ErrorCode::UNSUPPORTED_FEATURE});
            }
            altimeter_ = [[CMAltimeter alloc] init];
            [altimeter_
                startRelativeAltitudeUpdatesToQueue:operation_queue_
                                        withHandler:^(CMAltitudeData* data, NSError* error) {
                                          Publish(
                                              samples,
                                              data,
                                              error,
                                              Pressure{
                                                  data.pressure.doubleValue * 1000.0,
                                                  std::nullopt});
                                        }];
            break;
        }
#endif
        default: return Result<void>::Failure({ErrorCode::NOT_FOUND});
        }
        return Result<void>::Success();
    }

    /**
     * @brief Transfers a callback result to the session's thread.
     * @return Measurement, empty queue or a service error.
     */
    Pending Poll() override {
        return samples_->Poll();
    }

private:

    /**
     * @brief Starts fused motion with the best available heading reference.
     * @param kind Output quantity selected for the fused stream.
     * @param acceleration Gravity or user component for an accelerometer stream.
     * @param interval Requested interval in seconds.
     */
    void StartDeviceMotion(Kind kind, AccelerationMode acceleration, double interval) {
        const auto samples    = samples_;
        const bool hasHeading = HasHeading();
        const auto frame      = hasHeading ? CMAttitudeReferenceFrameXMagneticNorthZVertical
                                           : CMAttitudeReferenceFrameXArbitraryZVertical;
        manager_.deviceMotionUpdateInterval = interval;
        [manager_
            startDeviceMotionUpdatesUsingReferenceFrame:frame
                                                toQueue:operation_queue_
                                            withHandler:^(CMDeviceMotion* motion, NSError* error) {
                                              if (motion == nil || error != nil) {
                                                  Publish(samples, motion, error, Vector{});
                                                  return;
                                              }
                                              if (kind == Kind::ACCELEROMETER) {
                                                  Publish(
                                                      samples,
                                                      motion,
                                                      nil,
                                                      Acceleration(
                                                          acceleration == AccelerationMode::GRAVITY
                                                              ? motion.gravity
                                                              : motion.userAcceleration));
#if !TARGET_OS_VISION
                                              } else if (kind == Kind::MAGNETOMETER) {
                                                  const auto field = motion.magneticField;
                                                  Publish(
                                                      samples,
                                                      motion,
                                                      nil,
                                                      Vector{
                                                          field.field.x * 1e-6,
                                                          field.field.y * 1e-6,
                                                          field.field.z * 1e-6},
                                                      Calibration(field.accuracy));
                                              } else if (kind == Kind::COMPASS) {
                                                  if (@available(iOS 11.0, watchOS 4.0, *)) {
                                                      const auto heading = motion.heading;
                                                      if (heading >= 0.0 && heading < 360.0) {
                                                          Publish(
                                                              samples,
                                                              motion,
                                                              nil,
                                                              Compass{
                                                                  heading,
                                                                  Calibration(motion.magneticField
                                                                                  .accuracy)});
                                                      }
                                                  }
#endif
                                              } else {
                                                  const auto q = motion.attitude.quaternion;
                                                  auto       rotation =
                                                      RotationFromQuaternion(q.x, q.y, q.z, q.w);
                                                  if (!hasHeading) {
                                                      rotation.z_ = 0.0;
                                                  }
                                                  Publish(samples, motion, nil, rotation);
                                              }
                                            }];
    }

    /**
     * @brief ARC-owned sensor objects and queue. Blocks retain only the shared sample buffer.
     */
    CMMotionManager* manager_;
#if !TARGET_OS_VISION
    CMAltimeter* altimeter_ = nil;
#endif
    NSOperationQueue*            operation_queue_;
    std::shared_ptr<SampleQueue> samples_;
};

}  // namespace

/**
 * @brief Enumerates Core Motion capabilities on the current mobile Apple device.
 * @return Available Core Motion endpoints.
 */
Result<std::vector<SensorInfo>> DiscoverAppleMotion() {
    @autoreleasepool {
        CMMotionManager*        manager = [[CMMotionManager alloc] init];
        const bool              motion  = manager.deviceMotionAvailable;
        const bool              heading = motion && HasHeading();
        std::vector<SensorInfo> sensors;
        const auto add = [&](Kind kind, const char* id, const char* name) -> SensorInfo& {
            SensorInfo info;
            info.kind_        = kind;
            info.id_          = std::string(kPrefix) + id;
            info.description_ = name;
            info.is_default_  = true;
            return sensors.emplace_back(std::move(info));
        };

        if (manager.accelerometerAvailable) {
            auto& info = add(Kind::ACCELEROMETER, "accel", "Core Motion accelerometer");
            if (motion) {
                info.features_.push_back(Feature::ACCELERATION_MODE);
            }
        }
        if (manager.gyroAvailable) {
            add(Kind::GYROSCOPE, "gyro", "Core Motion gyroscope");
        }
#if !TARGET_OS_VISION
        if (manager.magnetometerAvailable) {
            auto& info = add(Kind::MAGNETOMETER, "mag", "Core Motion magnetometer");
            if (motion) {
                info.features_.push_back(Feature::GEO_VALUES);
            }
        }
#endif
        if (motion) {
            auto& info = add(Kind::ROTATION, "rotation", "Core Motion attitude");
            if (heading) {
                info.features_.push_back(Feature::ROTATION_Z);
                if (@available(iOS 11.0, watchOS 4.0, *)) {
                    add(Kind::COMPASS, "compass", "Core Motion magnetic heading");
                }
            }
        }
#if !TARGET_OS_VISION
        if ([CMAltimeter isRelativeAltitudeAvailable]) {
            add(Kind::PRESSURE, "pressure", "Core Motion barometer");
        }
#endif
        return Result<std::vector<SensorInfo>>::Success(std::move(sensors));
    }
}

/**
 * @brief Opens the native endpoint without coupling callback lifetime to the reader object.
 * @param info Endpoint discovered on this device.
 * @param options Requested configuration for the reader.
 * @return Active native stream or its startup error.
 */
Result<std::unique_ptr<Reader>> OpenAppleMotion(const SensorInfo& info, const Options& options) {
    @autoreleasepool {
        if (!info.id_.starts_with(kPrefix)) {
            return Result<std::unique_ptr<Reader>>::Failure({ErrorCode::NOT_FOUND});
        }
        auto reader =
            std::make_unique<AppleReader>([[CMMotionManager alloc] init], options.buffer_size_);
        const auto started = reader->Start(info.kind_, options);
        if (!started) {
            return Result<std::unique_ptr<Reader>>::Failure(started.GetError());
        }
        return Result<std::unique_ptr<Reader>>::Success(std::move(reader));
    }
}

}  // namespace XOS::Sensors::Detail
