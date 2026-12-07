/**
 * @file dns-question.h
 * @brief Describes a DNS question submitted to an application.
 */

#ifndef XOS_SERVICE_DNS_QUESTION_H
#define XOS_SERVICE_DNS_QUESTION_H

#include <cstdint>
#include <string>

namespace XOS::Service {

/**
 * @brief A DNS question in presentation form with an absolute, lowercase name.
 */
struct DnsQuestion {
    std::string   name_;   ///< Absolute name with a trailing dot and decimal escapes as needed.
    std::uint16_t type_;   ///< Wire query type, such as 1 for A or 28 for AAAA.
    std::uint16_t class_;  ///< Wire query class, normally 1 for IN.
};

}  // namespace XOS::Service

#endif  // XOS_SERVICE_DNS_QUESTION_H
