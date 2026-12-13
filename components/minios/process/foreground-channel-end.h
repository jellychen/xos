/**
 * @file foreground-channel-end.h
 * @brief Shared foreground pipe endpoint.
 */

#ifndef MINIOS_PROCESS_FOREGROUND_CHANNEL_END_H
#define MINIOS_PROCESS_FOREGROUND_CHANNEL_END_H

#include "process/descriptor.h"

namespace XOS::MiniOS::Detail {

struct Channel;

/**
 * @brief Shared endpoint retained by descriptor aliases and fork children.
 */
struct ChannelEnd : OpenDescription {
    /**
     * @brief Owning channel, released after both reference counts reach zero.
     */
    Channel* channel_;
};

}  // namespace XOS::MiniOS::Detail

#endif
