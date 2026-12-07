/**
 * @file dns-answer.h
 * @brief Describes one DNS answer record for the queried name.
 */

#ifndef XOS_SERVICE_DNS_ANSWER_H
#define XOS_SERVICE_DNS_ANSWER_H

#include <cstdint>
#include <string>

namespace XOS::Service {

/**
 * @brief An answer with the queried owner name and class.
 */
struct DnsAnswer {
    std::uint16_t type_;  ///< Wire record type, such as 1 for A.
    std::uint32_t ttl_;   ///< Time to live in seconds.
    std::string   data_;  ///< Wire RDATA. Names in RDATA must be uncompressed.
};

}  // namespace XOS::Service

#endif  // XOS_SERVICE_DNS_ANSWER_H
