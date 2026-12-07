/**
 * @file ntp.cc
 * @brief Produces standard-size unicast NTP replies without maintaining peer state.
 */

#include "ntp.h"

#include <cstdint>

namespace XOS::Service::Detail {
namespace {

/**
 * @brief Encode UTC as a network-order NTP timestamp with era rollover.
 * @param output Eight output octets within the packet.
 * @param time UTC timestamp to encode.
 */
void SetTimestamp(char* output, std::chrono::system_clock::time_point time) {
    using namespace std::chrono;
    constexpr std::int64_t kUnixOffset = 2'208'988'800;
    const auto             whole       = floor<seconds>(time.time_since_epoch());
    const auto             nanos = duration_cast<nanoseconds>(time.time_since_epoch() - whole);
    const auto             upper = static_cast<std::uint32_t>(whole.count() + kUnixOffset);
    const auto lower = (static_cast<std::uint64_t>(nanos.count()) << 32U) / 1'000'000'000U;
    const auto value = (static_cast<std::uint64_t>(upper) << 32U) | lower;
    for (unsigned index = 0; index < 8; ++index) {
        output[index] = static_cast<char>(value >> (56U - index * 8U));
    }
}

}  // namespace

/**
 * @brief Build a unicast NTP reply using the host UTC clock as the local reference.
 * @param request Basic NTP request.
 * @param received UTC timestamp taken on receipt.
 * @param reference UTC timestamp captured when the listener started.
 * @return A response of exactly 48 octets for a supported client packet.
 */
std::string AnswerNtp(
    std::string_view                      request,
    std::chrono::system_clock::time_point received,
    std::chrono::system_clock::time_point reference) {
    if (request.size() != 48) {
        return {};
    }
    const auto flags   = static_cast<unsigned char>(request[0]);
    const auto version = (flags >> 3U) & 7U;
    if ((flags & 7U) != 3 || (version != 3 && version != 4)) {
        return {};
    }
    std::string reply(48, '\0');
    reply[0]  = static_cast<char>((version << 3U) | 4U);
    reply[1]  = 10;                      // Local clock, below ordinary synchronized time sources.
    reply[2]  = request[2];              // Echo the client's advertised polling interval.
    reply[3]  = static_cast<char>(-10);  // Conservative millisecond-scale precision.
    reply[9]  = 1;  // Local reference dispersion of one second in 16.16 format.
    reply[12] = 127;
    reply[13] = 127;
    reply[14] = 1;
    SetTimestamp(reply.data() + 16, reference);
    reply.replace(24, 8, request.substr(40, 8));
    SetTimestamp(reply.data() + 32, received);
    SetTimestamp(reply.data() + 40, std::chrono::system_clock::now());
    return reply;
}

}  // namespace XOS::Service::Detail
