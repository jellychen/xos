/**
 * @file client.h
 * @brief Synchronous and asynchronous DNS over HTTPS queries.
 */

#ifndef NXR_NET_PROTOCOL_DNS_CLIENT_H
#define NXR_NET_PROTOCOL_DNS_CLIENT_H

#include "core/async-callback.h"
#include "protocol/http/client-options.h"
#include "response.h"
#include "protocol/http/request-options.h"

#include <future>
#include <memory>
#include <string_view>

namespace Net {

/**
 * @brief Resolves DNS wire queries through a caller-selected HTTPS endpoint.
 */
class DnsClient final {
public:

    /**
     * @brief Configure a DNS over HTTPS endpoint and its HTTP transport.
     * @param endpoint Absolute HTTPS URL, usually ending in /dns-query.
     * @param options HTTP transport limits and optional TLS trust bundle.
     * @throws std::invalid_argument If the endpoint is not an absolute HTTPS URL.
     */
    explicit DnsClient(std::string_view endpoint, ClientOptions options = {});

    /**
     * @brief Resolve one IN-class DNS question and wait for the reply.
     * @param name ASCII domain name. Unicode names use their DNS A-label form.
     * @param type Requested record type.
     * @param options Per-query HTTP deadline, cancellation and headers.
     * @return DNS response, including DNS error codes such as NXDOMAIN.
     * @throws Error If the HTTP request or DNS message validation fails.
     */
    [[nodiscard]] DnsResponse
    Resolve(std::string_view name, DnsType type = DnsType::A, RequestOptions options = {}) const;

    /**
     * @brief Resolve one DNS question asynchronously.
     * @param name ASCII domain name encoded before returning.
     * @param type Requested record type.
     * @param options Per-query HTTP deadline, cancellation and headers.
     * @return Future for the DNS response or a transport error.
     * @throws Error If the shared reactor cannot admit the operation.
     */
    [[nodiscard]] std::future<DnsResponse> ResolveAsync(
        std::string_view name,
        DnsType          type    = DnsType::A,
        RequestOptions   options = {}) const;

    /**
     * @brief Start the operation and report its outcome on the shared Net callback thread.
     * @param name ASCII domain name encoded before returning.
     * @param onComplete Owned callback for the completed outcome.
     * @param type Requested record type.
     * @param options Per-query HTTP deadline, cancellation and headers.
     * @return Future settled after the callback returns, carrying any operation or callback failure.
     */
    std::future<void> ResolveWithCallback(
        std::string_view name,
        AsyncCallback<DnsResponse> onComplete,
        DnsType type = DnsType::A,
        RequestOptions options = {}) const;

private:

    /**
     * @brief Submit with the selected completion.
     * @param name ASCII domain name encoded before returning.
     * @param type Requested record type.
     * @param options Per-query HTTP deadline, cancellation and headers.
     * @param completion Owned result endpoint.
     */
    void StartResolve(
        std::string_view name,
        DnsType type,
        RequestOptions options,
        Detail::Completion<DnsResponse> completion) const;


    struct Impl;

    /**
     * @brief Shared endpoint and HTTP client retained by pending DNS operations.
     */
    std::shared_ptr<Impl> impl_;
};

}  // namespace Net

#endif  // NXR_NET_PROTOCOL_DNS_CLIENT_H
