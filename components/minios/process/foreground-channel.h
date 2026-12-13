/**
 * @file foreground-channel.h
 * @brief Foreground pipe storage and ownership.
 */

#ifndef MINIOS_PROCESS_FOREGROUND_CHANNEL_H
#define MINIOS_PROCESS_FOREGROUND_CHANNEL_H

#include "process/foreground-channel-end.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief One page of FIFO storage serialized by the foreground syscall owner.
 */
struct Channel {
    /**
     * @brief Read description shared by all consumers.
     */
    ChannelEnd reader_;

    /**
     * @brief Write description shared by all producers.
     */
    ChannelEnd writer_;

    /**
     * @brief Kernel page allocated on the first nonempty write.
     */
    uintptr_t page_;

    /**
     * @brief Offset of the oldest unread byte in the circular page.
     */
    size_t head_;

    /**
     * @brief Number of unread bytes, at most one page.
     */
    size_t used_;

    /**
     * @brief Stable anonymous inode shared by both endpoints.
     */
    unsigned inode_;
};

}  // namespace XOS::MiniOS::Detail

#endif
