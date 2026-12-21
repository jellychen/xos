/**
 * @file message-record.h
 * @brief Typed storage for pooled and full-page message payloads.
 */

#ifndef MINIOS_PROCESS_MESSAGE_RECORD_H
#define MINIOS_PROCESS_MESSAGE_RECORD_H

#include "process/message.h"

#include <stddef.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Owns a contiguous payload directly after the queue links.
 * @tparam Capacity Maximum payload length in bytes for this class.
 */
template <size_t Capacity>
struct MessageRecord : Message {
    /**
     * @brief Bytes initialized by the sender before publication.
     */
    char bytes_[Capacity];
};

}  // namespace XOS::MiniOS::Detail

#endif
