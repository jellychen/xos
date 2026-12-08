/**
 * @file proximity.mm
 * @brief Manages main-thread ownership of UIKit proximity monitoring.
 */

#include "proximity.h"

#import <Foundation/Foundation.h>
#import <UIKit/UIKit.h>

#include <utility>

namespace XOS::Sensors::Detail {
namespace {

using Clock   = std::chrono::steady_clock;
using Pending = Result<std::optional<Reading>>;

/**
 * @brief Number of owned sessions and monitoring state inherited from the application.
 * @details Accessed only from the UIKit main thread.
 */
std::size_t kUsers      = 0;
bool        kWasEnabled = false;

/**
 * @brief Returns UIKit proximity measurements while holding one monitoring lease.
 */
class ProximityReader final : public Reader {
public:

    /**
     * @brief Configures polling cadence before touching UIKit.
     * @param interval Time between readings.
     */
    explicit ProximityReader(Clock::duration interval) noexcept : interval_(interval) {
    }

    /**
     * @brief Enables the proximity sensor if needed.
     * @return Success or an error if iOS exposes no usable proximity sensor.
     */
    Result<void> Start() {
        UIDevice* device = UIDevice.currentDevice;
        if (kUsers == 0) {
            kWasEnabled                       = device.proximityMonitoringEnabled;
            device.proximityMonitoringEnabled = YES;
            if (!device.proximityMonitoringEnabled) {
                return Result<void>::Failure({ErrorCode::NOT_FOUND});
            }
        }
        ++kUsers;
        acquired_ = true;
        return Result<void>::Success();
    }

    /**
     * @brief Restores app monitoring state when the last sensor session ends.
     */
    ~ProximityReader() override {
        if (acquired_ && --kUsers == 0 && !kWasEnabled) {
            UIDevice.currentDevice.proximityMonitoringEnabled = NO;
        }
    }

    /**
     * @brief Reads the UIKit near flag on the main thread.
     * @return Sample, no scheduled sample yet, or disconnected monitoring.
     */
    Pending Poll() override {
        UIDevice* device = UIDevice.currentDevice;
        if (!device.proximityMonitoringEnabled) {
            return Pending::Failure({ErrorCode::DISCONNECTED});
        }
        const auto now = Clock::now();
        if (now < next_) {
            return Pending::Success(std::nullopt);
        }

        next_ = now + interval_;
        Reading reading;
        reading.value_ = static_cast<bool>(device.proximityState);
        return Pending::Success(std::move(reading));
    }

private:

    /**
     * @brief Polling cadence, next eligible snapshot and held monitoring lease.
     */
    Clock::duration   interval_;
    Clock::time_point next_     = Clock::time_point::min();
    bool              acquired_ = false;
};

}  // namespace

/**
 * @brief Adds the UIKit proximity candidate on eligible devices.
 * @param sensors Endpoint catalog to append to.
 */
void DiscoverProximity(std::vector<SensorInfo>& sensors) {
#if TARGET_OS_IOS && !TARGET_OS_MACCATALYST
    if (NSThread.isMainThread &&
        UIDevice.currentDevice.userInterfaceIdiom == UIUserInterfaceIdiomPhone) {
        SensorInfo info;
        info.kind_        = Kind::PROXIMITY;
        info.id_          = "ios:proximity";
        info.description_ = "UIKit proximity";
        info.is_default_  = true;
        sensors.push_back(std::move(info));
    }
#else
    static_cast<void>(sensors);
#endif
}

/**
 * @brief Opens the UIKit monitor on its required thread.
 * @param options Software snapshot frequency.
 * @return A reader, or an error if called outside the main thread or without hardware.
 */
Result<std::unique_ptr<Reader>> OpenProximity(const Options& options) {
    if (!NSThread.isMainThread) {
        return Result<std::unique_ptr<Reader>>::Failure({ErrorCode::INVALID_ARGUMENT});
    }
    const auto rate = options.rate_hz_ > 0.0 ? options.rate_hz_ : 20.0;
    if (rate < 0.1 || rate > 100.0) {
        return Result<std::unique_ptr<Reader>>::Failure({ErrorCode::UNSUPPORTED_FEATURE});
    }
    const auto interval =
        std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(1.0 / rate));
    auto       reader  = std::make_unique<ProximityReader>(interval);
    const auto started = reader->Start();
    if (!started) {
        return Result<std::unique_ptr<Reader>>::Failure(started.GetError());
    }
    return Result<std::unique_ptr<Reader>>::Success(std::move(reader));
}

}  // namespace XOS::Sensors::Detail
