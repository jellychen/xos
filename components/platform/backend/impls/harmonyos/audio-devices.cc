/**
 * @file audio-devices.cc
 * @brief Inspects and observes HarmonyOS AudioKit input and output devices.
 */

#include "observation.h"
#include "../../status-internal.h"
#include "../../../../../common/functional/scope-exit.h"

#if __has_include(<ohaudio/native_audio_routing_manager.h>)
#include <ohaudio/native_audio_device_base.h>
#include <ohaudio/native_audio_manager.h>
#include <ohaudio/native_audio_routing_manager.h>

#include <atomic>
#include <mutex>

namespace XOS::Platform::Internal {
namespace {

// Keep the function table loaded for queued AudioKit callbacks.
class AudioRoutingApi final {
public:

    // Managers, descriptor accessors and matching registration and teardown functions.
    void* library_ = dlopen("libohaudio.so", RTLD_LOCAL | RTLD_NOW);
    decltype(&OH_AudioManager_GetAudioRoutingManager) manager_ =
        HarmonySymbol<decltype(manager_)>(library_, "OH_AudioManager_GetAudioRoutingManager");
    decltype(&OH_AudioRoutingManager_GetDevices) devices_ =
        HarmonySymbol<decltype(devices_)>(library_, "OH_AudioRoutingManager_GetDevices");
    decltype(&OH_AudioRoutingManager_ReleaseDevices) release_ =
        HarmonySymbol<decltype(release_)>(library_, "OH_AudioRoutingManager_ReleaseDevices");
    decltype(&OH_AudioDeviceDescriptor_GetDeviceId) id_ =
        HarmonySymbol<decltype(id_)>(library_, "OH_AudioDeviceDescriptor_GetDeviceId");
    decltype(&OH_AudioDeviceDescriptor_GetDeviceType) type_ =
        HarmonySymbol<decltype(type_)>(library_, "OH_AudioDeviceDescriptor_GetDeviceType");
    decltype(&OH_AudioDeviceDescriptor_GetDeviceRole) role_ =
        HarmonySymbol<decltype(role_)>(library_, "OH_AudioDeviceDescriptor_GetDeviceRole");
    decltype(&OH_AudioRoutingManager_RegisterDeviceChangeCallback) add_ =
        HarmonySymbol<decltype(add_)>(
            library_,
            "OH_AudioRoutingManager_RegisterDeviceChangeCallback");
    decltype(&OH_AudioRoutingManager_UnregisterDeviceChangeCallback) remove_ =
        HarmonySymbol<decltype(remove_)>(
            library_,
            "OH_AudioRoutingManager_UnregisterDeviceChangeCallback");
};

/**
 * @brief Returns the shared table of AudioKit routing symbols.
 * @return Process-owned runtime function table.
 */
const AudioRoutingApi& RoutingApi() {
    static const auto* const api = new AudioRoutingApi;
    return *api;
}

// The system owns the manager and uses it to release each callback's descriptors.
std::atomic<OH_AudioRoutingManager*> callbackManager;

/**
 * @brief Releases an AudioKit event payload and wakes the inventory worker.
 * @param devices Device descriptors transferred by AudioKit for this notification.
 * @return Zero after handling the notification.
 */
std::int32_t AudioDevicesChanged(
    OH_AudioDevice_ChangeType,
    OH_AudioDeviceDescriptorArray* devices) {
    if (devices) {
        RoutingApi().release_(callbackManager.load(), devices);
    }
    PublishStatusSignal(StatusTopic::AUDIO_DEVICES);
    return 0;
}

/**
 * @brief Shares one system routing callback between active status workers.
 */
struct AudioRoutingObservation {
    /**
     * @brief Registers a worker and acquires the process-wide AudioKit listener.
     * @param signal Worker wake function.
     * @return True if the system accepted the registration.
     */
    bool Start(SignalStatus signal) {
        const auto& api = RoutingApi();
        if (!api.manager_ || !api.add_ || !api.remove_ || !api.release_) {
            return false;
        }
        listener_ = ListenForStatusSignals(StatusTopic::AUDIO_DEVICES, std::move(signal));
        std::lock_guard lock(mutex_);
        if (users_ == 0) {
            OH_AudioRoutingManager* manager = nullptr;
            if (api.manager_(&manager) != 0 || !manager) {
                return false;
            }
            callbackManager.store(manager);
            if (api.add_(manager, AUDIO_DEVICE_FLAG_ALL, AudioDevicesChanged) != 0) {
                return false;
            }
        }
        ++users_;
        active_ = true;
        return true;
    }

    /**
     * @brief Detaches the system routing callback when the final worker leaves.
     */
    ~AudioRoutingObservation() {
        if (active_) {
            std::lock_guard lock(mutex_);
            if (--users_ == 0) {
                RoutingApi().remove_(callbackManager.load(), AudioDevicesChanged);
            }
        }
    }

    // The mutex protects the count and the API registration shared by subscriptions.
    static inline std::mutex mutex_;
    static inline unsigned   users_ = 0;
    std::shared_ptr<void>    listener_;
    bool                     active_ = false;
};

}  // namespace

/**
 * @brief Checks for the symbols needed to enumerate and release native endpoint descriptors.
 * @return True when endpoint inventory is available in this SDK and OS version.
 */
bool HasHarmonyAudioDevicesReader() {
    const auto& api = RoutingApi();
    return api.manager_ && api.devices_ && api.release_ && api.id_ && api.type_ && api.role_;
}

/**
 * @brief Reads AudioKit's local microphone and headphone endpoints.
 * @return Recognized connected devices or a native capability error.
 */
Result<AudioDevicesStatus> ReadNativeAudioDevices() {
    const auto& api = RoutingApi();
    if (!HasHarmonyAudioDevicesReader()) {
        return Unsupported();
    }
    OH_AudioRoutingManager*        manager = nullptr;
    OH_AudioDeviceDescriptorArray* devices = nullptr;
    if (api.manager_(&manager) != 0 || !manager ||
        api.devices_(manager, AUDIO_DEVICE_FLAG_ALL, &devices) != 0 || !devices) {
        return Unavailable("Could not enumerate HarmonyOS audio endpoints");
    }
    const XOS::Common::ScopeExit release([&]() noexcept { api.release_(manager, devices); });
    AudioDevicesStatus      snapshot;
    for (std::uint32_t index = 0; devices->descriptors && index < devices->size; ++index) {
        auto*               descriptor = devices->descriptors[index];
        OH_AudioDevice_Type type{};
        OH_AudioDevice_Role role{};
        std::uint32_t       id = 0;
        if (!descriptor || api.id_(descriptor, &id) != 0 || api.type_(descriptor, &type) != 0 ||
            api.role_(descriptor, &role) != 0) {
            continue;
        }
        const bool headset = type == AUDIO_DEVICE_TYPE_WIRED_HEADSET ||
                             type == AUDIO_DEVICE_TYPE_USB_HEADSET ||
                             type == AUDIO_DEVICE_TYPE_BLUETOOTH_SCO;
        const bool input   = role == AUDIO_DEVICE_ROLE_INPUT;
        const bool speaker = role == AUDIO_DEVICE_ROLE_OUTPUT && type == AUDIO_DEVICE_TYPE_SPEAKER;
        if ((input && (headset || type == AUDIO_DEVICE_TYPE_MIC)) ||
            (role == AUDIO_DEVICE_ROLE_OUTPUT &&
             (headset || speaker || type == AUDIO_DEVICE_TYPE_WIRED_HEADPHONES))) {
            snapshot.devices_.push_back(
                {.id_        = std::to_string(id) + (input ? ":in" : ":out"),
                 .kind_      = input     ? AudioDeviceKind::MICROPHONE
                               : speaker ? AudioDeviceKind::SPEAKER
                                         : AudioDeviceKind::HEADPHONES,
                 .connected_ = true,
                 .active_    = std::nullopt,
                 .built_in_  = speaker             ? std::optional<bool>(true)
                               : headset || !input ? std::optional<bool>(false)
                                                   : std::nullopt});
        }
    }
    return snapshot;
}

/**
 * @brief Attaches the status worker to AudioKit device changes.
 * @param signal Callback that requests a fresh endpoint inventory.
 * @return Owning observation token or an empty token for sampling fallback.
 */
NativeObservation ObserveNativeAudioDevices(SignalStatus signal) {
    auto watch = std::make_shared<AudioRoutingObservation>();
    if (!watch->Start(std::move(signal))) {
        return {};
    }
    return {ObservationSource::NATIVE_AND_SAMPLED, std::move(watch)};
}

}  // namespace XOS::Platform::Internal
#else
namespace XOS::Platform::Internal {

/**
 * @brief Reports that the build SDK lacks the native routing API.
 * @return False on SDKs without endpoint inventory support.
 */
bool HasHarmonyAudioDevicesReader() {
    return false;
}

/**
 * @brief Reports lack of routing support when the build SDK has no AudioKit device API.
 * @return Unsupported status.
 */
Result<AudioDevicesStatus> ReadNativeAudioDevices() {
    return Unsupported();
}

/**
 * @brief Reports the absence of a native routing listener in this SDK.
 * @return Empty native observation.
 */
NativeObservation ObserveNativeAudioDevices(SignalStatus) {
    return {};
}

}  // namespace XOS::Platform::Internal
#endif
