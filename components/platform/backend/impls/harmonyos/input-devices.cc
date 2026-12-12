/**
 * @file input-devices.cc
 * @brief Enumerates and observes attached devices through optional HarmonyOS InputKit APIs.
 */

#include "observation.h"
#include "../../backend-internal.h"
#include "../../peripheral-native.h"
#include "common/functional/scope-exit.h"

#if defined(NXR_PLATFORM_HAS_HARMONY_INPUT_DEVICES)
#if __has_include(<multimodalinput/oh_input_manager.h>)
#include <multimodalinput/oh_input_manager.h>
#else
#include <input/oh_input_manager.h>
#endif
#include <mutex>

namespace XOS::Platform::Internal {
namespace {

// InputKit returns the evdev tags also used by the system's inputDevice source mapping.
constexpr std::int32_t kKeyboard = 1 << 1;
constexpr std::int32_t kMouse    = 1 << 2;
constexpr std::int32_t kTouchpad = 1 << 3;
constexpr std::int32_t kJoystick = 1 << 6;

/**
 * @brief Opens InputKit by its SDK library name or the earlier header spelling.
 * @return Process-lifetime library handle, or null when InputKit is unavailable.
 */
void* OpenInputLibrary() {
    if (auto* library = dlopen("libohinput.so", RTLD_LOCAL | RTLD_NOW)) {
        return library;
    }
    return dlopen("liboh_input.so", RTLD_LOCAL | RTLD_NOW);
}

/**
 * @brief Holds optional InputKit symbols for the lifetime of the process.
 */
struct InputApi {
    void*                            library_ = OpenInputLibrary();
    decltype(&OH_Input_GetDeviceIds) list_ =
        HarmonySymbol<decltype(list_)>(library_, "OH_Input_GetDeviceIds");
    decltype(&OH_Input_CreateDeviceInfo) create_ =
        HarmonySymbol<decltype(create_)>(library_, "OH_Input_CreateDeviceInfo");
    decltype(&OH_Input_DestroyDeviceInfo) free_ =
        HarmonySymbol<decltype(free_)>(library_, "OH_Input_DestroyDeviceInfo");
    decltype(&OH_Input_GetDevice) read_ =
        HarmonySymbol<decltype(read_)>(library_, "OH_Input_GetDevice");
    decltype(&OH_Input_GetDeviceName) name_ =
        HarmonySymbol<decltype(name_)>(library_, "OH_Input_GetDeviceName");
    decltype(&OH_Input_GetCapabilities) tags_ =
        HarmonySymbol<decltype(tags_)>(library_, "OH_Input_GetCapabilities");
    decltype(&OH_Input_RegisterDeviceListener) add_ =
        HarmonySymbol<decltype(add_)>(library_, "OH_Input_RegisterDeviceListener");
    decltype(&OH_Input_UnregisterDeviceListener) remove_ =
        HarmonySymbol<decltype(remove_)>(library_, "OH_Input_UnregisterDeviceListener");
};

/**
 * @brief Loads native reads and notification functions from the running system once.
 * @return Immutable symbol table.
 */
const InputApi& Api() {
    static const InputApi api;
    return api;
}

/** @brief Publishes a refresh when an input device is attached or removed. */
void DevicesChanged(std::int32_t) {
    PublishStatusSignal(StatusTopic::INPUT_DEVICES);
}

/** @brief Owns the one InputKit notification listener shared by active subscriptions. */
class InputObservation {
public:

    Input_DeviceListener listener_{
        .deviceAddedCallback   = DevicesChanged,
        .deviceRemovedCallback = DevicesChanged};
    bool registered_ = false;

    /** @brief Unregisters the callback record before it is destroyed. */
    ~InputObservation() {
        if (registered_) {
            Api().remove_(&listener_);
        }
    }
};

/**
 * @brief Reports a native InputKit failure without conflating it with an empty inventory.
 * @param status InputKit operation result.
 * @return Portable permission or service error.
 */
Error InputError(Input_Result status) {
    return status == INPUT_PERMISSION_DENIED
               ? Error{ErrorCode::PERMISSION_DENIED, "HarmonyOS input device access was denied"}
               : Unavailable("Could not read the HarmonyOS input device inventory");
}

}  // namespace

/** @brief Checks the runtime API used by the input inventory reader. */
bool HasHarmonyInputReader() {
    const auto& api = Api();
    return api.list_ && api.create_ && api.free_ && api.read_ && api.name_ && api.tags_;
}

/**
 * @brief Reads attached devices and classifies their system-reported input source tags.
 * @return Inventory for the roles exposed by InputKit or a service error.
 */
Result<InputDevicesStatus> ReadNativeInputDevices() {
    if (!HasHarmonyInputReader()) {
        return Unsupported();
    }
    const auto&               api = Api();
    std::vector<std::int32_t> ids(32);
    std::int32_t              count = 0;
    for (;;) {
        const auto status = api.list_(ids.data(), static_cast<std::int32_t>(ids.size()), &count);
        if (status != INPUT_SUCCESS) {
            return InputError(status);
        }
        if (count < 0 || static_cast<std::size_t>(count) > ids.size()) {
            return Unavailable("HarmonyOS returned an invalid input device count");
        }
        if (static_cast<std::size_t>(count) < ids.size()) {
            break;
        }
        if (ids.size() >= 4096) {
            return Unavailable("HarmonyOS input device inventory exceeds its enumeration limit");
        }
        ids.resize(ids.size() * 2);
    }
    auto* info = api.create_();
    if (!info) {
        return Unavailable("Could not allocate HarmonyOS input device information");
    }
    const XOS::Common::ScopeExit release([&]() noexcept { api.free_(&info); });
    InputDevicesStatus           snapshot{
                  .supported_kinds_ = {
                                       InputDeviceKind::KEYBOARD,
                                       InputDeviceKind::MOUSE,
                                       InputDeviceKind::TOUCHPAD,
                                       InputDeviceKind::GAMEPAD}
    };
    for (std::int32_t index = 0; index < count; ++index) {
        const auto status = api.read_(ids[index], &info);
        if (status == INPUT_PARAMETER_ERROR) {
            // A detached device can disappear between the list and descriptor reads.
            continue;
        }
        if (status != INPUT_SUCCESS) {
            return InputError(status);
        }
        std::int32_t tags = 0;
        if (const auto result = api.tags_(info, &tags); result != INPUT_SUCCESS) {
            return InputError(result);
        }
        char* name = nullptr;
        api.name_(info, &name);
        const auto add = [&](InputDeviceKind kind) {
            snapshot.devices_.push_back({std::to_string(ids[index]), name ? name : "", kind});
        };
        if (tags & kKeyboard) {
            add(InputDeviceKind::KEYBOARD);
        }
        if (tags & kTouchpad) {
            add(InputDeviceKind::TOUCHPAD);
        } else if (tags & kMouse) {
            add(InputDeviceKind::MOUSE);
        }
        if (tags & kJoystick) {
            add(InputDeviceKind::GAMEPAD);
        }
    }
    return snapshot;
}

/**
 * @brief Wakes subscribers using InputKit's device hot-plug listener.
 * @param signal Worker notification callback.
 * @return An owning native registration or an empty token for sampling fallback.
 */
NativeObservation ObserveHarmonyInputDevices(SignalStatus signal) {
    const auto& api = Api();
    if (!HasHarmonyInputReader() || !api.add_ || !api.remove_) {
        return {};
    }
    static std::mutex                      mutex;
    static std::weak_ptr<InputObservation> active;
    std::lock_guard                        lock(mutex);
    auto                                   native = active.lock();
    if (!native) {
        native = std::make_shared<InputObservation>();
        if (api.add_(&native->listener_) != INPUT_SUCCESS) {
            return {};
        }
        native->registered_ = true;
        active              = native;
    }
    return {
        ObservationSource::NATIVE_AND_SAMPLED,
        std::make_shared<std::pair<std::shared_ptr<InputObservation>, std::shared_ptr<void>>>(
            std::move(native),
            ListenForStatusSignals(StatusTopic::INPUT_DEVICES, std::move(signal)))};
}

}  // namespace XOS::Platform::Internal

#else

namespace XOS::Platform::Internal {

/**
 * @brief Reports that this SDK cannot compile InputKit device enumeration.
 * @return False when the required declarations are missing.
 */
bool HasHarmonyInputReader() {
    return false;
}

/**
 * @brief Supplies the fallback inventory reader on older SDKs.
 * @return An unsupported operation error.
 */
Result<InputDevicesStatus> ReadNativeInputDevices() {
    return Unsupported();
}

/**
 * @brief Skips native registration on SDKs without input device listeners.
 * @param signal Worker callback supplied by the subscription.
 * @return An empty observation.
 */
NativeObservation ObserveHarmonyInputDevices([[maybe_unused]] SignalStatus signal) {
    return {};
}

}  // namespace XOS::Platform::Internal

#endif
