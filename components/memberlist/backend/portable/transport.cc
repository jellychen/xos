/**
 * @file transport.cc
 * @brief Native-socket capability boundary for targets without a native socket adapter.
 */

#include "../../transport.h"
#include "../worker-io.h"

namespace XOS::Memberlist {

/**
 * @brief Reports the native socket availability for this target.
 * @param bind Unused native bind address.
 * @param advertise Unused native advertise address.
 * @param timeout Unused native stream deadline.
 * @param error Set to operation_not_supported.
 * @return Null. The caller can provide a host-backed Transport.
 */
std::unique_ptr<Transport> CreateNativeTransport(
    const Address&            bind,
    const Address&            advertise,
    std::chrono::milliseconds timeout,
    std::error_code&          error) {
    static_cast<void>(bind);
    static_cast<void>(advertise);
    static_cast<void>(timeout);
    error = std::make_error_code(std::errc::operation_not_supported);
    return {};
}

/**
 * @brief Parses a literal without calling the host resolver.
 * @param host Numeric endpoint text.
 * @param port Destination port.
 * @param error Set when host-side resolution is required.
 * @return Parsed numeric endpoint, or an empty vector.
 */
std::vector<Address> Resolve(std::string_view host, std::uint16_t port, std::error_code& error) {
    if (host.empty() || host.find('\0') != std::string_view::npos) {
        error = std::make_error_code(std::errc::invalid_argument);
        return {};
    }
    const auto address = Address::Parse(host, port);
    if (address.size_ == 0) {
        error = std::make_error_code(std::errc::operation_not_supported);
        return {};
    }
    error.clear();
    return {address};
}

}

namespace XOS::Memberlist::Detail {

/**
 * @brief Reports that portable transports currently provide no native handles.
 * @param transport Host-provided adapter.
 * @param handles Destination for native handles.
 * @return False, leaving the existing set unchanged.
 */
bool CollectWaitHandles(const Transport& transport, std::vector<WaitHandle>& handles) {
    static_cast<void>(transport);
    static_cast<void>(handles);
    return false;
}

/**
 * @brief Provides the native wait entry point on host-driven targets.
 * @param handles Unused descriptor set.
 * @param timeout Unused native wait duration.
 */
void WaitForNetwork(std::span<const WaitHandle> handles, std::chrono::milliseconds timeout) {
    static_cast<void>(handles);
    static_cast<void>(timeout);
}

}
