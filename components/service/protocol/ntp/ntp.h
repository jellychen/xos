/**
 * @file ntp.h
 * @brief Declares a minimal unicast NTP response from the host UTC clock.
 */

#ifndef XOS_SERVICE_NTP_H
#define XOS_SERVICE_NTP_H

#include <chrono>
#include <string>
#include <string_view>

namespace XOS::Service::Detail {

/**
 * @brief Respond to a basic NTPv3 or NTPv4 client packet.
 * @param request Borrowed 48-byte UDP payload.
 * @param received Local UTC time when the request was dispatched.
 * @param reference Local UTC time when the listener started.
 * @return One UDP reply, or an empty string for unsupported packet types.
 */
std::string AnswerNtp(
    std::string_view                      request,
    std::chrono::system_clock::time_point received,
    std::chrono::system_clock::time_point reference);

}  // namespace XOS::Service::Detail

#endif  // XOS_SERVICE_NTP_H
