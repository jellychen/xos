/**
 * @file idle-slot.h
 * @brief Compact destination identifiers shared by idle processors.
 */

#ifndef MINIOS_PROCESS_IDLE_SLOT_H
#define MINIOS_PROCESS_IDLE_SLOT_H

namespace XOS::MiniOS::Detail {

/**
 * @brief One densely packed destination index, independent of any CPU's mailbox.
 */
struct IdleSlot {
    /**
     * @brief Logical CPU granted when a donor claims this ring position.
     */
    unsigned idle_cpu_;
};

static_assert(sizeof(IdleSlot) == 4);

}  // namespace XOS::MiniOS::Detail

#endif
