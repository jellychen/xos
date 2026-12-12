/**
 * @file ice-server.h
 * @brief Configures a STUN or TURN endpoint.
 */

#ifndef XOS_RTC_ICE_SERVER_H
#define XOS_RTC_ICE_SERVER_H

#include <string>

namespace XOS::Rtc {

/**
 * @brief One ICE URL and the credentials required by a TURN relay.
 */
struct IceServer {
    /**
     * @brief STUN, TURN or TURNS URL.
     */
    std::string url_;
    /**
     * @brief TURN username, empty for anonymous access.
     */
    std::string username_;
    /**
     * @brief TURN credential, empty for anonymous access.
     */
    std::string password_;
};

}

#endif
