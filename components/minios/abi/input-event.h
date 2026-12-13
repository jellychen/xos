/**
 * @file input-event.h
 * @brief Keyboard and pointer events using the VirtIO input event encoding.
 */

#ifndef MINIOS_ABI_INPUT_EVENT_H
#define MINIOS_ABI_INPUT_EVENT_H

#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief One event published by an input device.
 */
struct InputEvent {
    /**
     * @brief Event class such as key, absolute axis or synchronization.
     */
    uint16_t type_;

    /**
     * @brief Input code within the event class.
     */
    uint16_t code_;

    /**
     * @brief Key state or axis value.
     */
    int32_t value_;
};

static_assert(sizeof(InputEvent) == 8);

}  // namespace XOS::MiniOS::Detail

#endif
