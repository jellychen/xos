/**
 * @file position.cc
 * @brief Adapts the HarmonyOS Location Kit C API when present.
 */

#include "../backend.h"

#if __has_include(<LocationKit/oh_location.h>)
#include "../../position-feed.h"

#include <cmath>
#include <cstdint>
#include <mutex>
#include <unordered_map>

#include <dlfcn.h>
#include <LocationKit/oh_location.h>
#endif

namespace XOS::Location::Detail {

#if __has_include(<LocationKit/oh_location.h>)
namespace {

/**
 * @brief Looks up optional Location Kit symbols without a hard runtime linkage.
 */
struct Kit {
    /**
     * @brief Open Location Kit for the lifetime of the process and any native callbacks.
     */
    void* library_ = dlopen("liblocation_ndk.so", RTLD_LAZY | RTLD_LOCAL);

    /**
     * @brief Look up a native entry point.
     * @tparam Function Function pointer declared by the Location Kit SDK.
     * @param name Exported symbol name.
     * @return Callable entry point or null on older devices.
     */
    template <class Function>
    Function Find(const char* name) const {
        return library_ ? reinterpret_cast<Function>(dlsym(library_, name)) : nullptr;
    }

    /**
     * @brief Native lifecycle, configuration, and position access functions.
     */
    decltype(&OH_Location_IsLocatingEnabled) enabled_ =
        Find<decltype(enabled_)>("OH_Location_IsLocatingEnabled");
    decltype(&OH_Location_StartLocating) start_ =
        Find<decltype(start_)>("OH_Location_StartLocating");
    decltype(&OH_Location_StopLocating) stop_ = Find<decltype(stop_)>("OH_Location_StopLocating");
    decltype(&OH_Location_CreateRequestConfig) create_ =
        Find<decltype(create_)>("OH_Location_CreateRequestConfig");
    decltype(&OH_Location_DestroyRequestConfig) destroy_ =
        Find<decltype(destroy_)>("OH_Location_DestroyRequestConfig");
    decltype(&OH_LocationRequestConfig_SetUseScene) scene_ =
        Find<decltype(scene_)>("OH_LocationRequestConfig_SetUseScene");
    decltype(&OH_LocationRequestConfig_SetCallback) callback_ =
        Find<decltype(callback_)>("OH_LocationRequestConfig_SetCallback");
    decltype(&OH_LocationInfo_GetBasicInfo) read_ =
        Find<decltype(read_)>("OH_LocationInfo_GetBasicInfo");
};

/**
 * @brief Retain the loaded symbols while native subscriptions can still deliver events.
 * @return Immutable function table shared by all requests.
 */
const Kit& GetKit() {
    static const Kit kit;
    return kit;
}

/**
 * @brief Protects live request IDs and buffers without relying on stop to drain old callbacks.
 */
std::mutex                                       requests_mutex;
std::unordered_map<std::uintptr_t, PositionFeed> requests;
std::uintptr_t                                   next_request = 0;

/**
 * @brief Map native location errors to the public API.
 * @param code Location Kit result code.
 * @return Public positioning error.
 */
Error MapError(Location_ResultCode code) {
    switch (code) {
    case LOCATION_PERMISSION_DENIED: return Error::PERMISSION_DENIED;
    case LOCATION_NOT_SUPPORTED:     return Error::UNSUPPORTED;
    case LOCATION_SWITCH_OFF:        return Error::SERVICE_DISABLED;
    case LOCATION_INVALID_PARAM:     return Error::INVALID_ARGUMENT;
    default:                         return Error::PROVIDER_UNAVAILABLE;
    }
}

/**
 * @brief Copy a native event before the framework returns ownership of its memory.
 * @param info Native location borrowed during this callback.
 * @param data Opaque request ID, valid for map lookup even during cleanup.
 */
void OnLocation(Location_Info* info, void* data) {
    if (!info) {
        return;
    }
    const auto                  id = reinterpret_cast<std::uintptr_t>(data);
    std::optional<PositionFeed> feed;
    {
        const std::lock_guard lock(requests_mutex);
        const auto            request = requests.find(id);
        if (request == requests.end()) {
            return;
        }
        feed.emplace(request->second);
    }

    // Retain only this feed while decoding. Other requests can unsubscribe concurrently.
    const auto raw = GetKit().read_(info);
    if (raw.timeForFix <= 0 || raw.timeForFix >= 9'000'000'000'000LL) {
        return;
    }
    Position position;
    position.latitude_  = raw.latitude;
    position.longitude_ = raw.longitude;
    position.timestamp_ = std::chrono::system_clock::time_point(
        std::chrono::duration_cast<std::chrono::system_clock::duration>(
            std::chrono::milliseconds(raw.timeForFix)));
    if (std::isfinite(raw.altitude) && raw.altitudeAccuracy >= 0) {
        position.altitude_meters_          = raw.altitude;
        position.vertical_accuracy_meters_ = raw.altitudeAccuracy;
    }
    if (std::isfinite(raw.accuracy) && raw.accuracy >= 0) {
        position.horizontal_accuracy_meters_ = raw.accuracy;
    }
    if (std::isfinite(raw.speed) && raw.speed >= 0) {
        position.speed_meters_per_second_ = raw.speed;
    }
    if (raw.direction >= 0 && raw.direction < 360) {
        position.course_degrees_ = raw.direction;
    }
    switch (raw.locationSourceType) {
    case LOCATION_SOURCE_TYPE_GNSS:
    case LOCATION_SOURCE_TYPE_RTK:     position.source_ = PositionSource::SATELLITE; break;
    case LOCATION_SOURCE_TYPE_NETWORK: position.source_ = PositionSource::NETWORK; break;
    default:                           break;
    }
    feed->Publish(position);
}

}  // namespace
#endif

/**
 * @brief Check the complete Location Kit interface, including devices older than the SDK.
 * @return True when the shared library exposes every mandatory entry point.
 */
bool HasLocationKit() noexcept {
#if __has_include(<LocationKit/oh_location.h>)
    const auto& kit = GetKit();
    return kit.enabled_ && kit.start_ && kit.stop_ && kit.create_ && kit.destroy_ && kit.scene_ &&
           kit.callback_ && kit.read_;
#else
    return false;
#endif
}

/**
 * @brief Subscribe for one position and release the native request when it completes.
 * @param options Accuracy and cache preferences.
 * @param deadline End of the total acquisition budget.
 * @param stop Shared cancellation handle.
 * @return Fix or a typed platform failure.
 */
PositionResult
GetSystemPosition(const RequestOptions& options, Deadline deadline, const Cancellation& stop) {
#if __has_include(<LocationKit/oh_location.h>)
    if (!HasLocationKit()) {
        return PositionResult::Failure(Error::UNSUPPORTED);
    }
    const auto& kit     = GetKit();
    bool        enabled = false;
    const auto  state   = kit.enabled_(&enabled);
    if (state != LOCATION_SUCCESS) {
        return PositionResult::Failure(MapError(state));
    }
    if (!enabled) {
        return PositionResult::Failure(Error::SERVICE_DISABLED);
    }

    const PositionFeed feed;
    const auto         provider = feed.MakeProvider();
    const std::unique_ptr<Location_RequestConfig, decltype(kit.destroy_)> config(
        kit.create_(), kit.destroy_);
    if (!config) {
        return PositionResult::Failure(Error::PLATFORM_ERROR);
    }
    std::uintptr_t id = 0;
    {
        const std::lock_guard lock(requests_mutex);
        id = ++next_request;
        requests.emplace(id, feed);
    }
    bool       active     = false;
    const auto unregister = [id, &kit, &active](Location_RequestConfig* request) {
        {
            const std::lock_guard lock(requests_mutex);
            requests.erase(id);
        }
        if (active) {
            kit.stop_(request);
        }
    };
    const std::unique_ptr<Location_RequestConfig, decltype(unregister)> subscription(
        config.get(), unregister);
    kit.scene_(
        config.get(),
        options.high_accuracy_ ? LOCATION_USE_SCENE_NAVIGATION
                               : LOCATION_USE_SCENE_DAILY_LIFE_SERVICE);
    kit.callback_(config.get(), &OnLocation, reinterpret_cast<void*>(id));
    const auto started = kit.start_(config.get());
    if (started != LOCATION_SUCCESS) {
        return PositionResult::Failure(MapError(started));
    }
    active = true;
    return provider(options, deadline, stop);
#else
    static_cast<void>(options);
    static_cast<void>(deadline);
    static_cast<void>(stop);
    return PositionResult::Failure(Error::UNSUPPORTED);
#endif
}

/**
 * @brief Read HarmonyOS's location switch without subscribing.
 * @param status Runtime snapshot. The switch API does not reveal the app's permission grant.
 */
void QuerySystemStatus(LocationStatus& status) {
#if __has_include(<LocationKit/oh_location.h>)
    bool       enabled = false;
    const auto state   = GetKit().enabled_(&enabled);
    if (state == LOCATION_NOT_SUPPORTED) {
        status.support_ = SystemSupport::UNSUPPORTED;
    } else if (state == LOCATION_SUCCESS) {
        status.services_ =
            enabled ? LocationServiceStatus::ENABLED : LocationServiceStatus::DISABLED;
    }
#else
    static_cast<void>(status);
#endif
}

}  // namespace XOS::Location::Detail
