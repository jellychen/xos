/**
 * @file message.h
 * @brief An on-demand frame stores one queued payload.
 */
#ifndef MINIOS_PROCESS_MESSAGE_H
#define MINIOS_PROCESS_MESSAGE_H

#include <stdint.h>

namespace XOS::MiniOS::Detail {

/** @brief Stable priority ordering is maintained by the owning queue. */
struct Message {
    Message* next_;
    unsigned size_;
    unsigned priority_;
    char bytes_[4080];
};

static_assert(sizeof(Message) == 4096);

}  // namespace XOS::MiniOS::Detail
#endif
