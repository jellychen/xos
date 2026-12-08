/**
 * @file network-interface-native.h
 * @brief Declares native readers and observers for local network interface metadata.
 */

#ifndef NXR_PLATFORM_BACKEND_NETWORK_INTERFACE_NATIVE_H
#define NXR_PLATFORM_BACKEND_NETWORK_INTERFACE_NATIVE_H

#include "native-observation.h"
#include "result.h"
#include "status/network-interfaces-status.h"

#include <algorithm>
#include <span>

namespace XOS::Platform::Internal {

/**
 * @brief Formats the current MAC address and discards an absent address reported as all zeros.
 * @param bytes Link-layer address octets returned by the provider.
 * @return A lowercase six-octet address or an empty value.
 */
inline std::optional<std::string> FormatMacAddress(std::span<const unsigned char> bytes) {
    constexpr std::size_t kMacBytes = 6;
    if (bytes.size() != kMacBytes ||
        std::all_of(bytes.begin(), bytes.end(), [](auto byte) { return byte == 0; })) {
        return std::nullopt;
    }
    constexpr char kHex[] = "0123456789abcdef";
    std::string    address(kMacBytes * 3 - 1, ':');
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        address[i * 3]     = kHex[bytes[i] >> 4];
        address[i * 3 + 1] = kHex[bytes[i] & 0x0f];
    }
    return address;
}

/**
 * @brief Returns the native read function when the target can inspect local interfaces.
 * @return Reader for local metadata or null on targets without a provider.
 */
auto NativeNetworkInterfaceReader() -> Result<NetworkInterfacesStatus> (*)();

/**
 * @brief Observes Apple system network path changes as refresh signals.
 * @param signal Callback that wakes the inventory worker.
 * @return Owning monitor or an empty token for sampled fallback.
 */
NativeObservation ObserveAppleNetworkInterfaces(SignalStatus signal);

/**
 * @brief Observes Windows IP interface and address changes.
 * @param signal Callback that wakes the inventory worker.
 * @return Owning notification registration or an empty token for sampled fallback.
 */
NativeObservation ObserveWindowsNetworkInterfaces(SignalStatus signal);

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_NETWORK_INTERFACE_NATIVE_H
