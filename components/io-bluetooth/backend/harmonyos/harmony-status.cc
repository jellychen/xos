/**
 * @file harmony-status.cc
 * @brief Reads the local Bluetooth switch through the HarmonyOS NDK.
 */

#include "../native.h"

#if __has_include(<ConnectivityKit/bluetooth/oh_bluetooth.h>)
#include <ConnectivityKit/bluetooth/oh_bluetooth.h>
#include <dlfcn.h>

namespace XOS::Bluetooth::Detail {
namespace {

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

}  // namespace

/**
 * @brief Creates the native HarmonyOS switch-status transport.
 * @return An owned backend for the Bluetooth NDK.
 */
std::unique_ptr<Backend> CreateNativeBackend() {
    return std::make_unique<HarmonyStatus>();
}

}  // namespace XOS::Bluetooth::Detail
#else
namespace XOS::Bluetooth::Detail {

/**
 * @brief Creates an unsupported transport for an SDK without the Bluetooth NDK.
 * @return An owned default backend.
 */
std::unique_ptr<Backend> CreateNativeBackend() {
    return std::make_unique<Backend>();
}

}  // namespace XOS::Bluetooth::Detail
#endif
