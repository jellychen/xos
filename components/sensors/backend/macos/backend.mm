/**
 * @file backend.mm
 * @brief Exposes Core Motion readings from supported headphones on macOS.
 */

#include "../platform.h"
#include "../conversion.h"
#include "../sample-queue.h"

#import <CoreMotion/CoreMotion.h>
#import <Foundation/Foundation.h>

#include <utility>

namespace XOS::Sensors::Detail {
namespace {

using Pending = Result<std::optional<Reading>>;

/**
 * @brief Measures acceleration, angular velocity and relative attitude from headphone motion.
 * @param motion Native Core Motion update.
 * @param kind Requested sensor quantity.
 * @param mode Acceleration components requested by the caller.
 * @return Reading in the library's units.
 */
Reading Decode(CMDeviceMotion* motion, Kind kind, AccelerationMode mode) {
    Reading reading;
    if (motion.timestamp >= 0.0 && motion.timestamp < 9e12) {
        reading.timestamp_ =
            std::chrono::microseconds(static_cast<std::int64_t>(motion.timestamp * 1000000.0));
    }

    if (kind == Kind::GYROSCOPE) {
        const auto rate = motion.rotationRate;
        reading.value_  = Vector{rate.x * kDegrees, rate.y * kDegrees, rate.z * kDegrees};
    } else if (kind == Kind::ROTATION) {
        const auto q     = motion.attitude.quaternion;
        auto       angle = RotationFromQuaternion(q.x, q.y, q.z, q.w);
        angle.z_         = 0.0;
        reading.value_   = angle;
    } else {
        const auto gravity = motion.gravity;
        const auto user    = motion.userAcceleration;
        Vector     result;
        if (mode != AccelerationMode::USER) {
            result = {
                -gravity.x * kStandardGravity,
                -gravity.y * kStandardGravity,
                -gravity.z * kStandardGravity};
        }
        if (mode != AccelerationMode::GRAVITY) {
            result.x_ -= user.x * kStandardGravity;
            result.y_ -= user.y * kStandardGravity;
            result.z_ -= user.z * kStandardGravity;
        }
        reading.value_ = result;
    }
    return reading;
}

/**
 * @brief Owns the headphone motion registration and decouples callback lifetime.
 */
class HeadphoneReader final : public Reader {
public:

    /**
     * @brief Starts one stream using the headset's fixed delivery cadence.
     * @param manager ARC-owned manager for the selected headset.
     * @param kind Public quantity to derive from native motion.
     * @param options Buffer capacity and acceleration mode.
     */
    HeadphoneReader(CMHeadphoneMotionManager* manager, Kind kind, const Options& options)
        API_AVAILABLE(macos(14.0))
        : manager_(manager),
          operation_queue_([[NSOperationQueue alloc] init]),
          samples_(std::make_shared<SampleQueue>(options.buffer_size_)) {
        operation_queue_.maxConcurrentOperationCount = 1;
        const auto samples                           = samples_;
        const auto mode                              = options.acceleration_;
        [manager_ startDeviceMotionUpdatesToQueue:operation_queue_
                                      withHandler:^(CMDeviceMotion* motion, NSError* error) {
                                        if (error != nil) {
                                            ErrorCode code = ErrorCode::DEVICE_ERROR;
                                            if ([error.domain isEqualToString:CMErrorDomain]) {
                                                if (error.code == CMErrorNotAuthorized ||
                                                    error.code == CMErrorNotEntitled) {
                                                    code = ErrorCode::PERMISSION_DENIED;
                                                } else if (error.code == CMErrorNotAvailable) {
                                                    code = ErrorCode::DISCONNECTED;
                                                }
                                            }
                                            samples->Fail({code, error.code});
                                        } else if (motion != nil) {
                                            samples->Push(Decode(motion, kind, mode));
                                        }
                                      }];
    }

    /**
     * @brief Stops native updates and cancels pending operation-queue deliveries.
     */
    ~HeadphoneReader() override {
        if (@available(macOS 14.0, *)) {
            [manager_ stopDeviceMotionUpdates];
            [operation_queue_ cancelAllOperations];
        }
    }

    /**
     * @brief Retrieves a delivered sample or observes loss of the sensor.
     * @return Pending sample, empty queue or native failure.
     */
    Pending Poll() override {
        if (@available(macOS 14.0, *)) {
            if (!manager_.deviceMotionAvailable) {
                return Pending::Failure({ErrorCode::DISCONNECTED});
            }
        }
        return samples_->Poll();
    }

private:

    /**
     * @brief ARC retains the native objects. Callback blocks retain only the sample queue.
     */
    CMHeadphoneMotionManager* manager_ API_AVAILABLE(macos(14.0));
    NSOperationQueue*                  operation_queue_;
    std::shared_ptr<SampleQueue>       samples_;
};

}  // namespace

/**
 * @brief Reports device motion endpoints for a compatible headset.
 * @return Available native endpoints, or unsupported on older versions of macOS.
 */
Result<std::vector<SensorInfo>> DiscoverPlatform() {
    if (@available(macOS 14.0, *)) {
        @autoreleasepool {
            CMHeadphoneMotionManager* manager = [[CMHeadphoneMotionManager alloc] init];
            std::vector<SensorInfo>   sensors;
            if (manager.deviceMotionAvailable) {
                for (const auto kind : {Kind::ACCELEROMETER, Kind::GYROSCOPE, Kind::ROTATION}) {
                    SensorInfo info;
                    info.kind_        = kind;
                    info.id_          = "macos:headphones";
                    info.description_ = "Core Motion headphones";
                    info.is_default_  = true;
                    if (kind == Kind::ACCELEROMETER) {
                        info.features_.push_back(Feature::ACCELERATION_MODE);
                    }
                    sensors.push_back(std::move(info));
                }
            }
            return Result<std::vector<SensorInfo>>::Success(std::move(sensors));
        }
    }
    return Result<std::vector<SensorInfo>>::Failure({ErrorCode::UNSUPPORTED_PLATFORM});
}

/**
 * @brief Validates host authorization and opens a headphone motion session.
 * @param info Descriptor from the Core Motion catalog.
 * @param options Settings, including the maximum pending sample count.
 * @return A reader or a permission, availability or feature error.
 */
Result<std::unique_ptr<Reader>> OpenPlatform(const SensorInfo& info, const Options& options) {
    if (@available(macOS 14.0, *)) {
        @autoreleasepool {
            if (info.id_ != "macos:headphones") {
                return Result<std::unique_ptr<Reader>>::Failure({ErrorCode::NOT_FOUND});
            }
            const auto authorization = [CMHeadphoneMotionManager authorizationStatus];
            if (authorization == CMAuthorizationStatusDenied ||
                authorization == CMAuthorizationStatusRestricted ||
                [[NSBundle mainBundle] objectForInfoDictionaryKey:@"NSMotionUsageDescription"] ==
                    nil) {
                return Result<std::unique_ptr<Reader>>::Failure(
                    {ErrorCode::PERMISSION_DENIED, authorization});
            }
            if (options.rate_hz_ != 0.0) {
                return Result<std::unique_ptr<Reader>>::Failure({ErrorCode::UNSUPPORTED_FEATURE});
            }

            CMHeadphoneMotionManager* manager = [[CMHeadphoneMotionManager alloc] init];
            if (!manager.deviceMotionAvailable) {
                return Result<std::unique_ptr<Reader>>::Failure({ErrorCode::DISCONNECTED});
            }
            return Result<std::unique_ptr<Reader>>::Success(
                std::make_unique<HeadphoneReader>(manager, info.kind_, options));
        }
    }
    return Result<std::unique_ptr<Reader>>::Failure({ErrorCode::UNSUPPORTED_PLATFORM});
}

}  // namespace XOS::Sensors::Detail
