/**
 * @file platform-tests.cc
 * @brief Verifies the endpoint factory contract with and without a native backend.
 */

#include <net-p2p/endpoint.h>

#include <iostream>
#include <system_error>

using namespace XOS::NetP2p;

/**
 * @brief Checks public endpoint creation and address-based symbol availability.
 * @return Zero when the result matches the backend's capabilities.
 */
int main() {
    std::error_code error;
    const bool      native = Endpoint::IsSupported();
    if (IsCurrentSystemSupported() !=
        (native ? XOS::SystemSupport::SUPPORTED : XOS::SystemSupport::UNSUPPORTED)) {
        std::cerr << "System support disagrees with the QUIC backend\n";
        return 1;
    }
    if (!native) {
        const auto endpoint = Endpoint::Bind(error);
        if (endpoint || error != std::errc::operation_not_supported) {
            std::cerr << "An unavailable QUIC backend did not report unsupported\n";
            return 1;
        }
#if defined(__cpp_exceptions)
        try {
            const Endpoint direct;
        } catch (const std::system_error& failure) {
            return failure.code() == std::errc::operation_not_supported ? 0 : 1;
        }
        return 1;
#else
        return 0;
#endif
    }

    // Bad input must remain distinct from a missing transport.
    const auto endpoint = Endpoint::Bind(error, {"invalid IP", 0, {}});
    if (endpoint || error != std::errc::invalid_argument) {
        std::cerr << "An invalid address did not report invalid_argument\n";
        return 1;
    }
    return 0;
}
