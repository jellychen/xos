/**
 * @file bluetooth.cc
 * @brief Reads the HarmonyOS radio and bridges switch requests and events through ArkTS.
 */

#include "bluetooth.h"
#include "host/bluetooth-binding.h"

#if __has_include(<ConnectivityKit/bluetooth/oh_bluetooth.h>)
#include <ConnectivityKit/bluetooth/oh_bluetooth.h>
#define NXR_HARMONY_BLUETOOTH_NDK
#endif

#include <dlfcn.h>

#include <cstdint>
#include <mutex>
#include <utility>

namespace XOS::Platform {
namespace {

using namespace Internal;

// Negative values carry the errors reported by the ArkTS ConnectivityKit adapter.
constexpr std::int32_t kUnavailable = -1;
constexpr std::int32_t kDenied      = -201;
constexpr std::int32_t kUnsupported = -801;

/**
 * @brief Protects the ability-owned endpoint and status across native worker threads.
 */
struct BluetoothHost {
    std::mutex                  mutex_;
    napi_env                    env_      = nullptr;
    napi_threadsafe_function    dispatch_ = nullptr;
    std::optional<std::int32_t> state_;
};

/**
 * @brief Returns the binding storage used by detached status workers.
 * @return Process-lifetime host state.
 */
BluetoothHost& Host() {
    static auto* const host = new BluetoothHost;
    return *host;
}

/**
 * @brief Releases the ability endpoint and requests a fresh status read.
 */
void ClearHost(void* owner) {
    auto&            host = Host();
    std::unique_lock lock(host.mutex_);
    if (host.env_ != owner) {
        return;
    }
    const auto dispatch = std::exchange(host.dispatch_, nullptr);
    host.env_           = nullptr;
    host.state_.reset();
    lock.unlock();
    if (dispatch) {
        napi_release_threadsafe_function(dispatch, napi_tsfn_abort);
    }
    PublishStatusSignal(StatusTopic::BLUETOOTH, StatusSignal::RECONFIGURE);
}

/**
 * @brief Routes a queued power request to the ability-owned ArkTS handler.
 * @param env Live environment, or null during shutdown.
 * @param callback The host function that uses the system confirmation UI.
 * @param data Pointer to the immutable requested state.
 */
void DispatchPower(napi_env env, napi_value callback, void*, void* data) {
    if (!env || !callback || !data) {
        return;
    }
    napi_value argument{};
    napi_value receiver{};
    if (napi_get_boolean(env, *static_cast<const bool*>(data), &argument) == napi_ok &&
        napi_get_undefined(env, &receiver) == napi_ok &&
        napi_call_function(env, receiver, callback, 1, &argument, nullptr) ==
            napi_pending_exception) {
        // An application handler must not leave an exception pending on the ability's JS queue.
        napi_value ignored{};
        napi_get_and_clear_last_exception(env, &ignored);
    }
}

/**
 * @brief Sets the observation and control endpoint owned by the current environment.
 * @param env The calling Node-API environment.
 * @param callback Function accepting a power request, or null for observation only.
 * @param state Current state from that environment, or no value when detached.
 * @return Whether the endpoint was updated.
 */
bool UpdateHost(napi_env env, napi_value callback, std::optional<std::int32_t> state) {
    auto&            host = Host();
    std::unique_lock lock(host.mutex_);
    if (host.env_ && host.env_ != env) {
        return false;
    }
    if (!host.env_ && state) {
        if (napi_add_env_cleanup_hook(env, &ClearHost, env) != napi_ok) {
            return false;
        }
        host.env_ = env;
    }

    napi_threadsafe_function next = nullptr;
    if (callback) {
        napi_value name{};
        if (napi_create_string_utf8(env, "Platform Bluetooth", NAPI_AUTO_LENGTH, &name) !=
                napi_ok ||
            napi_create_threadsafe_function(
                env,
                callback,
                nullptr,
                name,
                1,
                1,
                nullptr,
                nullptr,
                nullptr,
                &DispatchPower,
                &next) != napi_ok) {
            return false;
        }
        if (napi_unref_threadsafe_function(env, next) != napi_ok) {
            napi_release_threadsafe_function(next, napi_tsfn_abort);
            return false;
        }
    }
    const auto previous = std::exchange(host.dispatch_, next);
    host.state_         = state;
    if (!state && host.env_) {
        napi_remove_env_cleanup_hook(env, &ClearHost, env);
        host.env_ = nullptr;
    }
    lock.unlock();
    if (previous) {
        napi_release_threadsafe_function(previous, napi_tsfn_abort);
    }
    PublishStatusSignal(StatusTopic::BLUETOOTH, StatusSignal::RECONFIGURE);
    return true;
}

/**
 * @brief Decodes the switch state shared by ConnectivityKit's C and ArkTS APIs.
 * @param state The switch state or the negated host failure code.
 * @return The portable snapshot or the reason it could not be obtained.
 */
Result<BluetoothStatus> DecodeState(std::int32_t state) {
    switch (state) {
    case 0:            return BluetoothStatus{BluetoothState::OFF, {}};
    case 1:            return BluetoothStatus{BluetoothState::TURNING_ON, {}};
    case 2:            return BluetoothStatus{BluetoothState::ON, {}};
    case 3:            return BluetoothStatus{BluetoothState::TURNING_OFF, {}};
    case 4:
    case 5:
    case 6:            return BluetoothStatus{BluetoothState::LOW_ENERGY_ONLY, {}};
    case kUnsupported: return BluetoothStatus{BluetoothState::NOT_PRESENT, {}};
    case kDenied:      return Error{ErrorCode::PERMISSION_DENIED, "HarmonyOS denied Bluetooth access"};
    default:           return Unavailable("HarmonyOS could not read the Bluetooth switch");
    }
}

#if defined(NXR_HARMONY_BLUETOOTH_NDK)
/**
 * @brief Resolves the optional switch API without making its library a startup dependency.
 * @return The runtime reader or a null pointer on older devices.
 */
auto NativeReader() {
    static const auto reader = [] {
        const auto library = dlopen("libbluetooth_ndk.so", RTLD_NOW | RTLD_LOCAL);
        return library ? reinterpret_cast<decltype(&OH_Bluetooth_GetBluetoothSwitchState)>(
                             dlsym(library, "OH_Bluetooth_GetBluetoothSwitchState"))
                       : nullptr;
    }();
    return reader;
}
#endif

/**
 * @brief Tests whether the Bluetooth switch API can be called on the current runtime.
 * @return True when the native reader was resolved.
 */
bool NativeReaderAvailable() {
#if defined(NXR_HARMONY_BLUETOOTH_NDK)
    return NativeReader() != nullptr;
#else
    return false;
#endif
}

/**
 * @brief Reads the optional NDK switch API without requiring its library at app startup.
 * @return A switch state or absence of the runtime API.
 */
std::optional<std::int32_t> ReadNativeState() {
#if defined(NXR_HARMONY_BLUETOOTH_NDK)
    const auto reader = NativeReader();
    if (reader) {
        using CanUse             = bool (*)(const char*);
        static const auto canUse = reinterpret_cast<CanUse>(dlsym(RTLD_DEFAULT, "canIUse"));
        if (canUse && !canUse("SystemCapability.Communication.Bluetooth.Core")) {
            return kUnsupported;
        }
        Bluetooth_SwitchState state{};
        return reader(&state) == BLUETOOTH_SUCCESS ? static_cast<std::int32_t>(state)
                                                   : kUnavailable;
    }
#endif
    return std::nullopt;
}

}  // namespace

/**
 * @brief Applies a binding request from the application's ArkTS module.
 * @param env Owner environment.
 * @param info Optional power endpoint and current state.
 * @return JavaScript boolean indicating whether binding succeeded.
 */
napi_value BindHarmonyBluetooth(napi_env env, napi_callback_info info) {
    std::size_t    count = 2;
    napi_value     arguments[2]{};
    napi_valuetype type{};
    std::int32_t   state   = kUnavailable;
    bool           applied = false;
    if (napi_get_cb_info(env, info, &count, arguments, nullptr, nullptr) == napi_ok && count > 0 &&
        napi_typeof(env, arguments[0], &type) == napi_ok) {
        if (type == napi_undefined) {
            applied = UpdateHost(env, nullptr, std::nullopt);
        } else if (
            (type == napi_function || type == napi_null) && count == 2 &&
            napi_get_value_int32(env, arguments[1], &state) == napi_ok) {
            applied = UpdateHost(env, type == napi_function ? arguments[0] : nullptr, state);
        }
    }
    napi_value result{};
    napi_get_boolean(env, applied, &result);
    return result;
}

/**
 * @brief Refreshes the cached snapshot after a Bluetooth status event.
 * @param env The environment delivering the event.
 * @param info Snapshot value supplied by the host callback.
 * @return JavaScript boolean indicating whether the snapshot was accepted.
 */
napi_value ReportHarmonyBluetoothState(napi_env env, napi_callback_info info) {
    std::size_t  count = 1;
    napi_value   argument{};
    std::int32_t state         = kUnavailable;
    bool         applied       = false;
    bool         sourceChanged = false;
    if (napi_get_cb_info(env, info, &count, &argument, nullptr, nullptr) == napi_ok && count == 1 &&
        napi_get_value_int32(env, argument, &state) == napi_ok) {
        auto&           host = Host();
        std::lock_guard lock(host.mutex_);
        if (host.env_ == env && host.state_) {
            sourceChanged = (*host.state_ >= 0) != (state >= 0);
            host.state_   = state;
            applied       = true;
        }
    }
    if (applied) {
        PublishStatusSignal(
            StatusTopic::BLUETOOTH,
            sourceChanged ? StatusSignal::RECONFIGURE : StatusSignal::REFRESH);
    }
    napi_value result{};
    napi_get_boolean(env, applied, &result);
    return result;
}

namespace Internal {

/**
 * @brief Samples the native API or the last observed state on SDKs without the native reader.
 * @return Bluetooth snapshot or portable provider error.
 */
Result<BluetoothStatus> ReadHarmonyBluetooth() {
    const auto native = ReadNativeState();
    if (native && *native != kUnavailable) {
        return DecodeState(*native);
    }
    auto&           host = Host();
    std::lock_guard lock(host.mutex_);
    if (host.state_) {
        return DecodeState(*host.state_);
    }
    return native ? DecodeState(*native) : Result<BluetoothStatus>{Unsupported()};
}

/**
 * @brief Checks for a native or host-provided status reader.
 * @return True when the current runtime offers at least one source.
 */
bool HasHarmonyBluetoothReader() {
    if (NativeReaderAvailable()) {
        return true;
    }
    auto&           host = Host();
    std::lock_guard lock(host.mutex_);
    return host.state_.has_value();
}

/**
 * @brief Checks whether a foreground host is ready to submit system switch requests.
 * @return Availability for the current hardware and host state.
 */
Availability HarmonyBluetoothControl() {
    auto&           host = Host();
    std::lock_guard lock(host.mutex_);
    if (host.state_ == kUnsupported) {
        return Availability::UNSUPPORTED;
    }
    if (host.state_ == kDenied) {
        return Availability::AUTHORIZATION_REQUIRED;
    }
    if (!host.state_ && !NativeReaderAvailable()) {
        return Availability::UNSUPPORTED;
    }
    return host.dispatch_ ? Availability::AUTHORIZATION_REQUIRED : Availability::UNAVAILABLE;
}

/**
 * @brief Enqueues an enable or disable request in the host's bounded command queue.
 * @param enabled Requested state for the system confirmation dialog.
 * @return Success after queueing or a capability or availability error.
 */
ActionResult SetHarmonyBluetooth(bool enabled) {
    static bool     on   = true;
    static bool     off  = false;
    auto&           host = Host();
    std::lock_guard lock(host.mutex_);
    if (host.state_ == kUnsupported) {
        return Unsupported();
    }
    if (host.state_ == kDenied) {
        return Error{ErrorCode::PERMISSION_DENIED, "HarmonyOS denied Bluetooth access"};
    }
    if (!host.dispatch_) {
        if (!host.state_ && !NativeReaderAvailable()) {
            return Unsupported();
        }
        return Unavailable("HarmonyOS requires a foreground Bluetooth host");
    }
    if (host.state_ == 1 || host.state_ == 3 || host.state_ == 4 || host.state_ == 6) {
        return Unavailable("The HarmonyOS Bluetooth switch is in transition");
    }
    if (napi_call_threadsafe_function(
            host.dispatch_, enabled ? &on : &off, napi_tsfn_nonblocking) != napi_ok) {
        return Unavailable("The HarmonyOS Bluetooth host is busy or shutting down");
    }
    return std::monostate{};
}

/**
 * @brief Determines whether the current host can publish native switch events.
 * @return Native plus sampled coverage or sampled coverage alone.
 */
ObservationSource HarmonyBluetoothSource() {
    auto&           host = Host();
    std::lock_guard lock(host.mutex_);
    return host.state_ && *host.state_ >= 0 ? ObservationSource::NATIVE_AND_SAMPLED
                                            : ObservationSource::SAMPLED;
}

/**
 * @brief Registers a status relay for native switch events from the current host.
 * @param signal Callback for snapshot refresh notifications.
 * @return Owning relay token with its current coverage.
 */
NativeObservation ObserveHarmonyBluetooth(SignalStatus signal) {
    return {
        HarmonyBluetoothSource(),
        ListenForStatusSignals(StatusTopic::BLUETOOTH, std::move(signal))};
}

}  // namespace Internal
}  // namespace XOS::Platform
