/**
 * @file message.h
 * @brief Stable priority list node shared by both payload storage classes.
 */

#ifndef MINIOS_PROCESS_MESSAGE_H
#define MINIOS_PROCESS_MESSAGE_H

namespace XOS::MiniOS::Detail {

/**
 * @brief Encodes the allocation class in the immutable message size.
 */
struct Message {
    /**
     * @brief Next record in descending priority and then arrival order.
     */
    Message* next_;

    /**
     * @brief Valid payload length in bytes, including zero-length records.
     */
    unsigned size_;

    /**
     * @brief Sender-selected priority below MQ_PRIO_MAX.
     */
    unsigned priority_;
};

}  // namespace XOS::MiniOS::Detail

#endif
