/**
 * @file client.h
 * @brief Read-only SNMPv2c GET requests.
 */

#ifndef NXR_NET_PROTOCOL_SNMP_CLIENT_H
#define NXR_NET_PROTOCOL_SNMP_CLIENT_H

#include "core/async-callback.h"
#include "core/stop-token.h"
#include "value.h"

#include <chrono>
#include <future>
#include <string_view>

namespace Net {

/**
 * @brief Reads a single object from an explicit SNMPv2c agent.
 */
class SnmpClient final {
public:

    /**
     * @brief Read an object by dotted OID.
     * @param address Numeric agent IP address.
     * @param community Caller-supplied SNMPv2c community.
     * @param oid Absolute dotted numeric object identifier.
     * @param port Agent's UDP port.
     * @param timeout Positive total query timeout in milliseconds, including any retry.
     * @param stop Optional cancellation token.
     * @return ASN.1 tag and value bytes.
     */
    [[nodiscard]] static SnmpValue Get(
        std::string_view          address,
        std::string_view          community,
        std::string_view          oid,
        std::uint16_t             port    = 161,
        std::chrono::milliseconds timeout = std::chrono::milliseconds{2000},
        Net::StopToken           stop    = {});

    /**
     * @brief Read an object asynchronously.
     * @param address Numeric agent address copied before return.
     * @param community SNMPv2c community copied before return.
     * @param oid Dotted OID encoded before return.
     * @param port Agent's UDP port.
     * @param timeout Positive total query timeout in milliseconds, including any retry.
     * @param stop Optional cancellation token.
     * @return Future for the ASN.1 value.
     */
    [[nodiscard]] static std::future<SnmpValue> GetAsync(
        std::string_view          address,
        std::string_view          community,
        std::string_view          oid,
        std::uint16_t             port    = 161,
        std::chrono::milliseconds timeout = std::chrono::milliseconds{2000},
        Net::StopToken           stop    = {});

    /**
     * @brief Start the operation and report its outcome on the shared Net callback thread.
     * @param address Numeric agent address copied before return.
     * @param community SNMPv2c community copied before return.
     * @param oid Dotted OID encoded before return.
     * @param onComplete Owned callback for the completed outcome.
     * @param port Agent's UDP port.
     * @param timeout Positive total query timeout in milliseconds, including any retry.
     * @param stop Optional cancellation token.
     * @return Future settled after the callback returns, carrying any operation or callback failure.
     */
    static std::future<void> GetWithCallback(
        std::string_view address,
        std::string_view community,
        std::string_view oid,
        AsyncCallback<SnmpValue> onComplete,
        std::uint16_t port = 161,
        std::chrono::milliseconds timeout = std::chrono::milliseconds{2000},
        Net::StopToken stop = {});

private:

    /**
     * @brief Submit with the selected completion.
     * @param address Numeric agent address copied before return.
     * @param community SNMPv2c community copied before return.
     * @param oid Dotted OID encoded before return.
     * @param port Agent's UDP port.
     * @param timeout Positive total query timeout in milliseconds, including any retry.
     * @param stop Optional cancellation token.
     * @param completion Owned result endpoint.
     */
    static void StartGet(
        std::string_view address,
        std::string_view community,
        std::string_view oid,
        std::uint16_t port,
        std::chrono::milliseconds timeout,
        Net::StopToken stop,
        Detail::Completion<SnmpValue> completion);
};

}  // namespace Net

#endif  // NXR_NET_PROTOCOL_SNMP_CLIENT_H
