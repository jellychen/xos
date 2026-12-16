/**
 * @file control.h
 * @brief Share fixed-width coordination state followed by aligned payload storage.
 */

#ifndef XOS_SME_CONTROL_H
#define XOS_SME_CONTROL_H

#include "cell.h"
#include "member.h"

namespace XOS::Sme::Detail {

/**
 * @brief Versioned wire layout signature. Increment when changing shared records.
 */
inline constexpr std::uint32_t kMagic = 0x534d4503;

/**
 * @brief Share fixed-width coordination state followed by aligned payload storage.
 */
struct alignas(64) Control {
    /**
     * @brief Atomic guard, zero when free, port index plus one or administrative sentinel.
     */
    alignas(64) std::uint32_t owner_;

    /**
     * @brief Atomic change sequence for compare-and-sleep.
     */
    std::uint32_t epoch_;

    /**
     * @brief Number of spinning and parked peers protected by the guard.
     */
    std::uint32_t waiters_;

    /**
     * @brief Atomic wake hint set by peers about to block in the kernel.
     */
    std::uint32_t parked_;

    /**
     * @brief Bitmap of currently registered ports.
     */
    std::uint32_t active_;

    /**
     * @brief Default queue recipients for the service pattern.
     */
    std::uint32_t targets_;

    /**
     * @brief Next pool search position.
     */
    std::uint32_t cursor_;

    /**
     * @brief Monotonic publication counter.
     */
    std::uint64_t sequence_;

    /**
     * @brief Monotonic port counter.
     */
    std::uint64_t generation_;

    /**
     * @brief Versioned layout signature committed last at initialization.
     */
    alignas(64) std::uint32_t magic_;

    /**
     * @brief Messaging semantics of the service.
     */
    Pattern pattern_;

    /**
     * @brief Maximum message size in bytes.
     */
    std::uint64_t capacity_;

    /**
     * @brief Application data layout tag.
     */
    std::uint64_t schema_;

    /**
     * @brief Number of physical slots.
     */
    std::uint32_t slots_;

    /**
     * @brief Per-recipient queue bound.
     */
    std::uint32_t depth_;

    /**
     * @brief Number of recent publications pinned for late subscribers.
     */
    std::uint32_t history_;

    /**
     * @brief Admission limit.
     */
    std::uint32_t max_ports_;

    /**
     * @brief Policy when a destination is full.
     */
    Overflow overflow_;

    /**
     * @brief Terminated metadata required at attach.
     */
    char attributes_[128];

    /**
     * @brief Port records addressed by bit position.
     */
    Member members_[kMaxPorts];

    /**
     * @brief Slot headers. Only slots_ entries are in use.
     */
    alignas(64) Cell cells_[kMaxSlots];
};

}  // namespace XOS::Sme::Detail

#endif  // XOS_SME_CONTROL_H
