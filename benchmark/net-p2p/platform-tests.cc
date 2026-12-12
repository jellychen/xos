/**
 * @file platform-tests.cc
 * @brief Verifies the endpoint factory contract with and without a native backend.
 */

#include <net-p2p/endpoint.h>

#include <iostream>
#include <system_error>
#include <type_traits>

using namespace XOS::NetP2p;

namespace {

/**
 * @brief Verify that an unsupported build rejects a bind even with stale error state.
 * @param options Bind settings, which must not be processed without a backend.
 * @return True if the factory reports the dedicated unsupported error.
 */
bool ReportsUnsupported(const EndpointOptions& options) {
    std::error_code error = std::make_error_code(std::errc::address_in_use);
    return !Endpoint::Bind(error, options) && error == std::errc::operation_not_supported;
}

}  // namespace

/**
 * @brief Checks public endpoint creation, cancellation and identity availability.
 * @return Zero when the result matches the backend's capabilities.
 */
int main() {
    const bool native = Endpoint::IsSupported();
#if defined(XOS_NET_P2P_EXPECT_UNSUPPORTED) || defined(__EMSCRIPTEN__) || defined(__wasi__)
    if (native) {
        std::cerr << "Unexpected native transport on an unsupported target\n";
        return 1;
    }
#endif
    if (IsCurrentSystemSupported() !=
        (native ? XOS::SystemSupport::SUPPORTED : XOS::SystemSupport::UNSUPPORTED)) {
        std::cerr << "System support disagrees with the QUIC backend\n";
        return 1;
    }

    /*
     * The identity codec must remain usable without a transport or cryptographic provider.
     */
    const EndpointId id{};
    if (EndpointId::Parse(id.ToString()) != id) {
        return 1;
    }
#if !defined(XOS_NET_P2P_NO_THREADS)
    StopSource source;
    const auto token = source.get_token();
    if (token.stop_requested() || !source.request_stop() || !token.stop_requested()) {
        return 1;
    }
#endif

    const EndpointOptions badAddress{"invalid IP", 0, {}};
    if (!native) {
        if (!ReportsUnsupported({}) || !ReportsUnsupported(badAddress)) {
            std::cerr << "An unavailable QUIC backend did not report unsupported\n";
            return 1;
        }
        std::cout << "Net P2P unsupported\n";
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
        try {
            const Endpoint direct;
        } catch (const std::system_error& failure) {
            return failure.code() == std::errc::operation_not_supported ? 0 : 1;
        }
        return 1;
#else
        static_assert(!std::is_default_constructible_v<Endpoint>);
        return 0;
#endif
    }

    /*
     * Bad input on a native target must remain distinct from a missing transport.
     */
    std::error_code error;
    if (Endpoint::Bind(error, badAddress) || error != std::errc::invalid_argument) {
        std::cerr << "An invalid address did not report invalid_argument\n";
        return 1;
    }
    std::cout << "Net P2P native QUIC\n";
    return 0;
}
