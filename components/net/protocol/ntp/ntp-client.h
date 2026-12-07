/**
 * @file ntp-client.h
 * @brief Synchronous and asynchronous NTPv4 client queries.
 */

#ifndef NXR_NET_PROTOCOL_NTP_NTP_CLIENT_H
#define NXR_NET_PROTOCOL_NTP_NTP_CLIENT_H

#include "../../core/stop-token.h"
#include "ntp-sample.h"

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
};

}  // namespace Net

#endif  // NXR_NET_PROTOCOL_NTP_NTP_CLIENT_H
