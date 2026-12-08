/**
 * @file harmony-status.cc
 * @brief Reads the local Bluetooth switch through the HarmonyOS NDK.
 */

#include "../native.h"

#if defined(XOS_BLUETOOTH_HAS_HARMONY_HOST)
#include "harmony-backend.h"
#endif

#if __has_include(<ConnectivityKit/bluetooth/oh_bluetooth.h>)
#include <ConnectivityKit/bluetooth/oh_bluetooth.h>
#include <dlfcn.h>
#endif

namespace XOS::Bluetooth::Detail {
namespace {

#if __has_include(<ConnectivityKit/bluetooth/oh_bluetooth.h>)
/**
 * @brief Uses the public NDK switch-state API, available starting at API 13.
 */
class HarmonyStatus final : public Backend {
public:

    /**
     * @brief Loads the runtime library lazily so the module can start on earlier API levels.
     */
    HarmonyStatus() : library_(dlopen("libbluetooth_ndk.so", RTLD_NOW | RTLD_LOCAL), dlclose) {
        if (library_) {
            get_state_ = reinterpret_cast<decltype(get_state_)>(
                dlsym(library_.get(), "OH_Bluetooth_GetBluetoothSwitchState"));
        }
    }

    /**
     * @brief Reads BLE or dual-mode radio power through the system SDK.
     * @return Observed power state or an error if the runtime cannot read it.
     */
    Result<AdapterStatus> GetStatus() override {
        if (!get_state_) {
            return Error::UNSUPPORTED;
        }
        Bluetooth_SwitchState state = BLUETOOTH_STATE_OFF;
        if (get_state_(&state) != BLUETOOTH_SUCCESS) {
            return Error::SYSTEM_ERROR;
        }
        // The API reports the switch, but an off switch does not establish hardware presence.
        AdapterStatus status;
        switch (state) {
        case BLUETOOTH_STATE_OFF:            status.power_ = Power::OFF; break;
        case BLUETOOTH_STATE_TURNING_ON:
        case BLUETOOTH_STATE_BLE_TURNING_ON: status.power_ = Power::TURNING_ON; break;
        case BLUETOOTH_STATE_ON:
        case BLUETOOTH_STATE_BLE_ON:
            status.power_    = Power::ON;
            status.presence_ = Presence::PRESENT;
            break;
        case BLUETOOTH_STATE_TURNING_OFF:
        case BLUETOOTH_STATE_BLE_TURNING_OFF: status.power_ = Power::TURNING_OFF; break;
        default:                              break;
        }
        return status;
    }

private:

    /**
     * @brief Keeps the process reference to the NDK library for as long as its symbol is used.
     */
    std::unique_ptr<void, decltype(&dlclose)> library_;
    /**
     * @brief Optional native Bluetooth switch query on the installed runtime.
     */
    decltype(&OH_Bluetooth_GetBluetoothSwitchState) get_state_ = nullptr;
};

#endif

/**
 * @brief Selects the NDK power-query provider when its SDK is available.
 * @return Backend that reports the available adapter status operations.
 */
std::unique_ptr<Backend> CreateStatusBackend() {
#if __has_include(<ConnectivityKit/bluetooth/oh_bluetooth.h>)
    return std::make_unique<HarmonyStatus>();
#else
    return std::make_unique<Backend>();
#endif
}

}  // namespace

/**
 * @brief Creates the HarmonyOS backend with the capabilities present in this build.
 * @return Native BLE transport with ArkTS integration or the NDK status fallback.
 */
std::unique_ptr<Backend> CreateNativeBackend() {
#if defined(XOS_BLUETOOTH_HAS_HARMONY_HOST)
    return CreateHarmonyHostBackend(CreateStatusBackend());
#else
    return CreateStatusBackend();
#endif
}

}  // namespace XOS::Bluetooth::Detail
