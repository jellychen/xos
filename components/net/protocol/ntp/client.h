/**
 * @file client.h
 * @brief Synchronous and asynchronous NTPv4 client queries.
 */

#ifndef NXR_NET_PROTOCOL_NTP_CLIENT_H
#define NXR_NET_PROTOCOL_NTP_CLIENT_H

#include "core/async-callback.h"
#include "core/stop-token.h"
#include "sample.h"

#include <future>
#include <string_view>

namespace Net {

/**
 * @brief Queries one NTP server and reports a sample for the caller to evaluate.
 */
class NtpClient final {
public:

    /**
     * @brief Measure time against an NTPv4 server.
     * @param address Numeric server IP address.
     * @param port Server UDP port.
     * @param timeout Positive operation timeout in milliseconds.
     * @param stop Optional cancellation token.
     * @return Network time sample, including offset and delay.
     */
    [[nodiscard]] static NtpSample Query(
        std::string_view          address,
        std::uint16_t             port    = 123,
        std::chrono::milliseconds timeout = std::chrono::milliseconds{2000},
        Net::StopToken           stop    = {});

    /**
     * @brief Measure time asynchronously.
     * @param address Numeric server IP address copied before returning.
     * @param port Server UDP port.
     * @param timeout Positive operation timeout in milliseconds.
     * @param stop Optional cancellation token.
     * @return Future for the network time sample.
     */
    [[nodiscard]] static std::future<NtpSample> QueryAsync(
        std::string_view          address,
        std::uint16_t             port    = 123,
        std::chrono::milliseconds timeout = std::chrono::milliseconds{2000},
        Net::StopToken           stop    = {});

    /**
     * @brief Start the operation and report its outcome on the shared Net callback thread.
     * @param address Numeric server IP address copied before returning.
     * @param onComplete Owned callback for the completed outcome.
     * @param port Server UDP port.
     * @param timeout Positive operation timeout in milliseconds.
     * @param stop Optional cancellation token.
     * @return Future settled after the callback returns, carrying any operation or callback failure.
     */
    static std::future<void> QueryWithCallback(
        std::string_view address,
        AsyncCallback<NtpSample> onComplete,
        std::uint16_t port = 123,
        std::chrono::milliseconds timeout = std::chrono::milliseconds{2000},
        Net::StopToken stop = {});

private:

    /**
     * @brief Submit with the selected completion.
     * @param address Numeric server IP address copied before returning.
     * @param port Server UDP port.
     * @param timeout Positive operation timeout in milliseconds.
     * @param stop Optional cancellation token.
     * @param completion Owned result endpoint.
     */
    static void StartQuery(
        std::string_view address,
        std::uint16_t port,
        std::chrono::milliseconds timeout,
        Net::StopToken stop,
        Detail::Completion<NtpSample> completion);
};

}  // namespace Net

#endif  // NXR_NET_PROTOCOL_NTP_CLIENT_H
