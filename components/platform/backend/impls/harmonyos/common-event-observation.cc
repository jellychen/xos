/**
 * @file common-event-observation.cc
 * @brief Observes HarmonyOS system clock, battery, and USB common events.
 */

#include "observation.h"

#include <cstring>
#include <mutex>

namespace XOS::Platform::Internal {
namespace {

// CommonEvent names for local USB host topology changes.
constexpr char kUsbAttached[] = "usual.event.hardware.usb.action.USB_DEVICE_ATTACHED";
constexpr char kUsbDetached[] = "usual.event.hardware.usb.action.USB_DEVICE_DETACHED";

struct CommonEvent_SubscribeInfo;
struct CommonEvent_Subscriber;
struct CommonEvent_RcvData;

/**
 * @brief Resolves CommonEvent functions on systems that expose the native API.
 */
class HarmonyCommonEventApi {
public:

    /**
     * @brief Checks that all entry points needed for a complete registration lifecycle were
     * resolved.
     * @return True when the required native entry points were resolved.
     */
    bool Available() const {
        return info_ && destroy_info_ && create_ && destroy_ && subscribe_ && unsubscribe_ &&
               event_;
    }

    using Callback    = void (*)(const CommonEvent_RcvData*);
    using Info        = CommonEvent_SubscribeInfo* (*)(const char*[], std::int32_t);
    using DestroyInfo = void (*)(CommonEvent_SubscribeInfo*);
    using Create      = CommonEvent_Subscriber* (*)(const CommonEvent_SubscribeInfo*, Callback);
    using Destroy     = void (*)(CommonEvent_Subscriber*);
    using Subscribe   = int (*)(const CommonEvent_Subscriber*);
    using Event       = const char* (*)(const CommonEvent_RcvData*);

    void*       library_ = dlopen("libohcommonevent.so", RTLD_NOW | RTLD_LOCAL);
    Info        info_    = HarmonySymbol<Info>(library_, "OH_CommonEvent_CreateSubscribeInfo");
    DestroyInfo destroy_info_ =
        HarmonySymbol<DestroyInfo>(library_, "OH_CommonEvent_DestroySubscribeInfo");
    Create    create_      = HarmonySymbol<Create>(library_, "OH_CommonEvent_CreateSubscriber");
    Destroy   destroy_     = HarmonySymbol<Destroy>(library_, "OH_CommonEvent_DestroySubscriber");
    Subscribe subscribe_   = HarmonySymbol<Subscribe>(library_, "OH_CommonEvent_Subscribe");
    Subscribe unsubscribe_ = HarmonySymbol<Subscribe>(library_, "OH_CommonEvent_UnSubscribe");
    Event     event_       = HarmonySymbol<Event>(library_, "OH_CommonEvent_GetEventFromRcvData");
};

/**
 * @brief Returns the shared native CommonEvent symbol table.
 * @return The process-lifetime CommonEvent function table.
 */
const HarmonyCommonEventApi& CommonEvents() {
    // Native callbacks can still access the table while the process is shutting down.
    static const auto* const api = new HarmonyCommonEventApi;
    return *api;
}

/**
 * @brief Classifies a borrowed CommonEvent and wakes the corresponding status workers.
 * @param data Borrowed provider payload valid for the duration of the call.
 */
void HarmonyCommonChanged(const CommonEvent_RcvData* data) {
    const char* kind = data ? CommonEvents().event_(data) : nullptr;
    if (!kind) {
        return;
    }
    if (std::strcmp(kind, "usual.event.TIME_CHANGED") == 0) {
        PublishStatusSignal(StatusTopic::CLOCK, StatusSignal::CLOCK_ADJUSTED);
    } else if (std::strcmp(kind, "usual.event.TIMEZONE_CHANGED") == 0) {
        PublishStatusSignal(StatusTopic::CLOCK, StatusSignal::INVALIDATED);
    } else if (std::strcmp(kind, kUsbAttached) == 0 || std::strcmp(kind, kUsbDetached) == 0) {
        PublishStatusSignal(StatusTopic::USB);
    } else {
        PublishStatusSignal(StatusTopic::POWER);
    }
}

/**
 * @brief Shares the process-wide CommonEvent registration across status workers.
 */
struct HarmonyCommonObservation {
    /**
     * @brief Attaches the worker to HarmonyOS common events.
     * @param topic Clock, power, or USB status topic.
     * @param signal Worker wake callback.
     * @return True when common events can reach this worker.
     */
    bool Start(StatusTopic topic, SignalStatus signal) {
        const auto& api = CommonEvents();
        if (!api.Available()) {
            return false;
        }
        listener_ = ListenForStatusSignals(topic, std::move(signal));
        std::lock_guard lock(mutex_);
        if (!users_) {
            const char* events[] = {
                "usual.event.TIME_CHANGED",
                "usual.event.TIMEZONE_CHANGED",
                "usual.event.BATTERY_CHANGED",
                "usual.event.POWER_CONNECTED",
                "usual.event.POWER_DISCONNECTED",
                kUsbAttached,
                kUsbDetached};
            info_ = api.info_(events, std::size(events));
            if (!info_) {
                return false;
            }
            subscriber_ = api.create_(info_, HarmonyCommonChanged);
            if (!subscriber_ || api.subscribe_(subscriber_) != 0) {
                Release(api);
                return false;
            }
        }
        ++users_;
        active_ = true;
        return true;
    }

    /**
     * @brief Removes the HarmonyOS subscription after the last worker is released.
     */
    ~HarmonyCommonObservation() {
        if (!active_) {
            return;
        }
        std::lock_guard lock(mutex_);
        if (--users_ == 0) {
            const auto& api = CommonEvents();
            api.unsubscribe_(subscriber_);
            Release(api);
        }
    }

private:

    /**
     * @brief Releases native handles after detaching the common event subscription.
     * @param api Resolved CommonEvent entry points.
     */
    static void Release(const HarmonyCommonEventApi& api) {
        if (subscriber_) {
            api.destroy_(subscriber_);
            subscriber_ = nullptr;
        }
        api.destroy_info_(info_);
        info_ = nullptr;
    }

    // The mutex protects the native filter, subscriber and count of active workers.
    static inline std::mutex                 mutex_;
    static inline CommonEvent_SubscribeInfo* info_       = nullptr;
    static inline CommonEvent_Subscriber*    subscriber_ = nullptr;
    static inline unsigned                   users_      = 0;

    // The relay selects this worker by topic. Active records a lease on the native subscriber.
    std::shared_ptr<void> listener_;
    bool                  active_ = false;
};

}  // namespace

/**
 * @brief Checks whether the CommonEvent subscription symbols can be loaded.
 * @return True when all required symbols are present.
 */
bool HasHarmonyCommonEvents() {
    return CommonEvents().Available();
}

/**
 * @brief Observes system clock, power, and USB common events.
 * @param topic Status topic to observe.
 * @param signal Callback that marks the subscription ready to refresh.
 * @return Owning token for the native registration, or an empty token when unavailable.
 */
NativeObservation ObserveHarmonyCommonEvents(StatusTopic topic, SignalStatus signal) {
    auto watch = std::make_shared<HarmonyCommonObservation>();
    if (!watch->Start(topic, std::move(signal))) {
        return {};
    }
    return {ObservationSource::NATIVE_AND_SAMPLED, std::move(watch)};
}

}  // namespace XOS::Platform::Internal
