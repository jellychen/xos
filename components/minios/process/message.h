/**
 * @file message.h
 * @brief An on-demand frame stores one queued payload.
 */

#ifndef MINIOS_PROCESS_MESSAGE_H
#define MINIOS_PROCESS_MESSAGE_H

#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Stable priority ordering is maintained by the owning queue.
 */
struct Message {
    /**
     * @brief Next message in priority order.
     */
    Message* next_;

    /**
     * @brief Valid payload length in bytes.
     */
    unsigned size_;

    /**
     * @brief Priority used for stable delivery ordering.
     */
    unsigned priority_;

    /**
     * @brief Owned payload copied from the sender.
     */
    char bytes_[4080];
};

static_assert(sizeof(Message) == 4096);

}  // namespace XOS::MiniOS::Detail

#endif
