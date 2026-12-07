/**
 * @file ntp-sample.h
 * @brief Network time, offset and delay returned by an NTP server.
 */

#ifndef NXR_NET_PROTOCOL_NTP_NTP_SAMPLE_H
#define NXR_NET_PROTOCOL_NTP_NTP_SAMPLE_H

#include <chrono>
#include <cstdint>

namespace Net {

/**
 * @brief A single NTPv4 client/server measurement.
 */
struct NtpSample {
    /**
     * @brief Server transmit timestamp mapped to the era nearest the local clock.
     */
    std::chrono::system_clock::time_point server_time_{};

    /**
     * @brief Estimated difference to add to the local clock and network round-trip delay.
     */
    std::chrono::nanoseconds offset_{}, delay_{};

    /**
     * @brief Stratum advertised by the server.
     */
    std::uint8_t stratum_ = 0;
};

}  // namespace Net

#endif  // NXR_NET_PROTOCOL_NTP_NTP_SAMPLE_H
