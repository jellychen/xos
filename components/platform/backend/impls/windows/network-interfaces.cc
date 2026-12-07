/**
 * @file network-interfaces.cc
 * @brief Reads and observes the local interface inventory using Windows IP Helper.
 */

#include "../../network-interface-native.h"
#include "../../backend-internal.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>

#include "observation.h"
#include "status-error.h"

namespace XOS::Platform::Internal {
namespace {

/**
 * @brief Copies the local IP address supplied by an IP Helper unicast entry.
 * @param source Native address record, valid for the lifetime of the adapter buffer.
 * @return Numeric address, prefix and zone, or an empty value for an invalid record.
 */
std::optional<IpAddress> ReadAddress(const IP_ADAPTER_UNICAST_ADDRESS& source) {
    const auto* socketAddress = source.Address.lpSockaddr;
    if (!socketAddress) {
        return std::nullopt;
    }
    char       text[INET6_ADDRSTRLEN]{};
    const auto family = socketAddress->sa_family;
    if (family == AF_INET && source.Address.iSockaddrLength >= sizeof(sockaddr_in)) {
        auto address = reinterpret_cast<const sockaddr_in*>(socketAddress)->sin_addr;
        if (InetNtopA(family, &address, text, sizeof(text))) {
            return IpAddress{
                .family_        = IpAddressFamily::IPV4,
                .address_       = text,
                .prefix_length_ = source.OnLinkPrefixLength <= 32
                                      ? std::optional<std::uint8_t>(source.OnLinkPrefixLength)
                                      : std::nullopt};
        }
    } else if (family == AF_INET6 && source.Address.iSockaddrLength >= sizeof(sockaddr_in6)) {
        const auto* scoped  = reinterpret_cast<const sockaddr_in6*>(socketAddress);
        auto        address = scoped->sin6_addr;
        if (InetNtopA(family, &address, text, sizeof(text))) {
            return IpAddress{
                .family_        = IpAddressFamily::IPV6,
                .address_       = text,
                .prefix_length_ = source.OnLinkPrefixLength <= 128
                                      ? std::optional<std::uint8_t>(source.OnLinkPrefixLength)
                                      : std::nullopt,
                .scope_id_      = scoped->sin6_scope_id
                                      ? std::optional<std::uint32_t>(scoped->sin6_scope_id)
                                      : std::nullopt};
        }
    }
    return std::nullopt;
}

/**
 * @brief Enumerates local adapters and addresses without opening a network connection.
 * @return Complete adapter inventory or an IP Helper error.
 */
Result<NetworkInterfacesStatus> ReadWindowsNetworkInterfaces() {
    constexpr ULONG kFlags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST |
                             GAA_FLAG_SKIP_DNS_SERVER | GAA_FLAG_INCLUDE_PREFIX |
                             GAA_FLAG_INCLUDE_ALL_INTERFACES;
    ULONG size = 15 * 1024;
    for (int attempt = 0; attempt < 4; ++attempt) {
        const auto count = (static_cast<std::size_t>(size) + sizeof(IP_ADAPTER_ADDRESSES) - 1) /
                           sizeof(IP_ADAPTER_ADDRESSES);
        std::vector<IP_ADAPTER_ADDRESSES> buffer(count);
        const ULONG result = GetAdaptersAddresses(AF_UNSPEC, kFlags, nullptr, buffer.data(), &size);
        if (result == ERROR_BUFFER_OVERFLOW) {
            continue;
        }
        if (result == ERROR_NO_DATA) {
            return NetworkInterfacesStatus{};
        }
        if (result != NO_ERROR) {
            return WindowsStatusError(result);
        }
        NetworkInterfacesStatus snapshot;
        for (auto* native = buffer.data(); native; native = native->Next) {
            if (!native->AdapterName || !*native->AdapterName) {
                continue;
            }
            const auto       index = native->IfIndex ? native->IfIndex : native->Ipv6IfIndex;
            NetworkInterface entry{
                .id_       = native->AdapterName,
                .name_     = native->FriendlyName ? WindowsStatusUtf8(native->FriendlyName) : "",
                .index_    = index ? std::optional<std::uint32_t>(index) : std::nullopt,
                .up_       = native->OperStatus == IfOperStatusUp,
                .loopback_ = native->IfType == IF_TYPE_SOFTWARE_LOOPBACK};
            if (entry.name_.empty()) {
                entry.name_ = entry.id_;
            }
            if (native->PhysicalAddressLength <= sizeof(native->PhysicalAddress)) {
                entry.mac_address_ =
                    FormatMacAddress({native->PhysicalAddress, native->PhysicalAddressLength});
            }
            for (auto* address = native->FirstUnicastAddress; address; address = address->Next) {
                if (auto value = ReadAddress(*address)) {
                    entry.addresses_.push_back(std::move(*value));
                }
            }
            snapshot.interfaces_.push_back(std::move(entry));
        }
        return snapshot;
    }
    return Unavailable("Windows adapter inventory changed during enumeration");
}

/**
 * @brief Owns the IP Helper address and interface notification registrations.
 */
class NetworkObservation final {
public:

    /**
     * @brief Retains the worker refresh callback for the native registration lifetime.
     * @param signal Worker callback that requests a fresh inventory.
     */
    explicit NetworkObservation(SignalStatus signal) : signal_(std::move(signal)) {
    }

    /**
     * @brief Cancels notifications and drains the callbacks before releasing their context.
     */
    ~NetworkObservation() {
        if (addresses_) {
            CancelMibChangeNotify2(addresses_);
        }
        if (interfaces_) {
            CancelMibChangeNotify2(interfaces_);
        }
    }

    /**
     * @brief Requests IPv4 and IPv6 address and interface notifications.
     * @return True when at least one source was registered.
     */
    bool Start() {
        const auto addresses =
            NotifyUnicastIpAddressChange(AF_UNSPEC, AddressChanged, this, FALSE, &addresses_);
        const auto interfaces =
            NotifyIpInterfaceChange(AF_UNSPEC, InterfaceChanged, this, FALSE, &interfaces_);
        return addresses == NO_ERROR || interfaces == NO_ERROR;
    }

private:

    /**
     * @brief Wakes the owning subscription after an IP address change.
     * @param context Live registration supplied to IP Helper.
     */
    static void CALLBACK
    AddressChanged(void* context, PMIB_UNICASTIPADDRESS_ROW, MIB_NOTIFICATION_TYPE) {
        static_cast<NetworkObservation*>(context)->Refresh();
    }

    /**
     * @brief Wakes the owning subscription after a network interface change.
     * @param context Live registration supplied to IP Helper.
     */
    static void CALLBACK
    InterfaceChanged(void* context, PMIB_IPINTERFACE_ROW, MIB_NOTIFICATION_TYPE) {
        static_cast<NetworkObservation*>(context)->Refresh();
    }

    /**
     * @brief Requests a snapshot without unwinding through a system callback.
     */
    void Refresh() const noexcept {
        try {
            signal_(StatusSignal::REFRESH);
        } catch (...) {
            // Sampling can still refresh the inventory if native delivery fails.
        }
    }

    // The handles remain registered only while this object owns the callback.
    SignalStatus signal_;
    HANDLE       addresses_  = nullptr;
    HANDLE       interfaces_ = nullptr;
};

}  // namespace

/**
 * @brief Supplies the Windows native adapter reader.
 * @return Function that reads IP Helper's local interface inventory.
 */
auto NativeNetworkInterfaceReader() -> Result<NetworkInterfacesStatus> (*)() {
    return ReadWindowsNetworkInterfaces;
}

/**
 * @brief Observes local interface or unicast address changes on Windows.
 * @param signal Callback that wakes the status worker.
 * @return Owning registration, or an empty token to use periodic reads.
 */
NativeObservation ObserveWindowsNetworkInterfaces(SignalStatus signal) {
    auto observation = std::make_shared<NetworkObservation>(std::move(signal));
    if (!observation->Start()) {
        return {};
    }
    return {ObservationSource::NATIVE_AND_SAMPLED, std::move(observation)};
}

}  // namespace XOS::Platform::Internal
