/**
 * @file cell.h
 * @brief Track one cache-line aligned payload by index without sharing pointers.
 */

#ifndef XOS_SME_CELL_H
#define XOS_SME_CELL_H

#include "message.h"

namespace XOS::Sme::Detail {

/**
 * @brief Track one cache-line aligned payload by index without sharing pointers.
 */
struct Cell {
    /**
     * @brief Immutable header once committed.
     */
    Message info_;

    /**
     * @brief Exclusive owner bit while a producer fills the bytes.
     */
    std::uint32_t writer_;

    /**
     * @brief One pending bit per recipient. A reader clears only its own bit.
     */
    std::uint32_t pending_;

    /**
     * @brief Combined number of pins, including repeated blackboard reads.
     */
    std::uint32_t readers_;

    /**
     * @brief Nonzero for history and the latest blackboard revision.
     */
    std::uint32_t retained_;

    /**
     * @brief Per-port pin counts for recovery after abrupt termination.
     */
    std::uint16_t pins_[kMaxPorts];
};

}  // namespace XOS::Sme::Detail

#endif  // XOS_SME_CELL_H
