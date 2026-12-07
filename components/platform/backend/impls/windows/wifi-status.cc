/**
 * @file wifi-status.cc
 * @brief Reads the current Windows Wi-Fi radio and connection.
 */

#include "observation.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "status-error.h"
#include "wlan-session.h"

namespace XOS::Platform::Internal {

struct WlanMemory {
    void* value_ = nullptr;

    /**
     * @brief Frees the allocation returned by a native WLAN query.
     */
    ~WlanMemory() {
        if (value_) {
            WlanFreeMemory(value_);
        }
    }
};

/**
 * @brief Reads radio and default connected Wi-Fi interface status.
 * @return Local Wi-Fi link information or an error obtaining it.
 */
Result<WifiStatus> WindowsWifi() {
    WlanSession session;
    DWORD       version = 0;
    auto        error   = WlanOpenHandle(2, nullptr, &version, &session.handle_);
    if (error != ERROR_SUCCESS) {
        return WindowsStatusError(error);
    }
    WLAN_INTERFACE_INFO_LIST* interfaces = nullptr;
    error = WlanEnumInterfaces(session.handle_, nullptr, &interfaces);
    WlanMemory interfaceMemory{interfaces};
    if (error != ERROR_SUCCESS || !interfaces) {
        return WindowsStatusError(error);
    }
    if (!interfaces->dwNumberOfItems) {
        return Unavailable("No Windows Wi-Fi interface");
    }
    const WLAN_INTERFACE_INFO* selected = &interfaces->InterfaceInfo[0];
    for (DWORD i = 0; i < interfaces->dwNumberOfItems; ++i) {
        if (interfaces->InterfaceInfo[i].isState == wlan_interface_state_connected) {
            selected = &interfaces->InterfaceInfo[i];
            break;
        }
    }
    WifiStatus wifi;
    wifi.connected_ = selected->isState == wlan_interface_state_connected;
    WlanMemory radio;
    DWORD      size = 0;
    if (WlanQueryInterface(
            session.handle_,
            &selected->InterfaceGuid,
            wlan_intf_opcode_radio_state,
            nullptr,
            &size,
            &radio.value_,
            nullptr) == ERROR_SUCCESS &&
        radio.value_ && size >= sizeof(WLAN_RADIO_STATE)) {
        const auto* data = static_cast<const WLAN_RADIO_STATE*>(radio.value_);
        for (DWORD i = 0; i < data->dwNumberOfPhys && i < WLAN_MAX_PHY_INDEX; ++i) {
            const auto& phy = data->PhyRadioState[i];
            if (phy.dot11HardwareRadioState == dot11_radio_state_on &&
                phy.dot11SoftwareRadioState == dot11_radio_state_on) {
                wifi.enabled_ = true;
                break;
            }
            if (phy.dot11HardwareRadioState == dot11_radio_state_off ||
                phy.dot11SoftwareRadioState == dot11_radio_state_off) {
                wifi.enabled_ = false;
            }
        }
    }
    if (*wifi.connected_) {
        wifi.enabled_ = true;
        WlanMemory connection;
        error = WlanQueryInterface(
            session.handle_,
            &selected->InterfaceGuid,
            wlan_intf_opcode_current_connection,
            nullptr,
            &size,
            &connection.value_,
            nullptr);
        if (error == ERROR_SUCCESS && connection.value_ &&
            size >= sizeof(WLAN_CONNECTION_ATTRIBUTES)) {
            const auto& association =
                static_cast<const WLAN_CONNECTION_ATTRIBUTES*>(connection.value_)
                    ->wlanAssociationAttributes;
            wifi.quality_percent_ = ValidPercent(association.wlanSignalQuality);
            wifi.tx_rate_mbps_    = association.ulTxRate / 1000.0;
            const auto& ssid      = association.dot11Ssid;
            if (ssid.uSSIDLength && ssid.uSSIDLength <= sizeof(ssid.ucSSID)) {
                wifi.ssid_ =
                    std::string(reinterpret_cast<const char*>(ssid.ucSSID), ssid.uSSIDLength);
            }
        }
    }
    return wifi;
}

}  // namespace XOS::Platform::Internal
