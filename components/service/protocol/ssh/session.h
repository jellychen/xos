/**
 * @file session.h
 * @brief Defines the server-side SSH conversation used by the service event loop.
 */

#ifndef XOS_SERVICE_PROTOCOL_SSH_SESSION_H
#define XOS_SERVICE_PROTOCOL_SSH_SESSION_H

#include "../../service.h"

namespace XOS::Service::Detail {

/**
 * @brief A single SSH connection with owned traffic and channel state.
 */
class SshSession {
public:

    /**
     * @brief Release stored traffic keys and channel state.
     */
    virtual ~SshSession() = default;

    /**
     * @brief Process complete packets and produce encrypted output.
     * @param input Unconsumed TCP input.
     * @param output Pending TCP output.
     * @return True when the connection should close.
     */
    virtual bool Process(std::string& input, std::string& output) = 0;
};

}  // namespace XOS::Service::Detail

#endif  // XOS_SERVICE_PROTOCOL_SSH_SESSION_H
