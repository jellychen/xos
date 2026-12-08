/**
 * @file pty-endpoint.h
 * @brief Shared open description of a pseudoterminal endpoint.
 */

#ifndef MINIOS_PROCESS_PTY_ENDPOINT_H
#define MINIOS_PROCESS_PTY_ENDPOINT_H

#include "process/descriptor.h"

namespace XOS::MiniOS::Detail {

struct Pty;

/**
 * @brief One independent open of a master or slave and its device slot.
 */
struct PtyEndpoint : OpenDescription {
    /**
     * @brief Device slot retained while this description has aliases.
     */
    Pty* device_;
};

}  // namespace XOS::MiniOS::Detail

#endif
