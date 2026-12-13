/**
 * @file poll.h
 * @brief Shared ABI for multiplexing descriptor events.
 */

#ifndef MINIOS_ABI_POLL_H
#define MINIOS_ABI_POLL_H

#include <stddef.h>
#include <stdint.h>

namespace XOS::MiniOS::Abi {

/*
 * Public native and compatibility select sets use the same word layout on AArch64.
 */
constexpr unsigned kSelectSetSize  = 1024;
constexpr unsigned kSelectWordBits = 64;

/*
 * Event bits shared with the user poll.h interface.
 */
constexpr uint16_t kPollRead        = 0x0001;
constexpr uint16_t kPollPriority    = 0x0002;
constexpr uint16_t kPollWrite       = 0x0004;
constexpr uint16_t kPollError       = 0x0008;
constexpr uint16_t kPollHangup      = 0x0010;
constexpr uint16_t kPollInvalid     = 0x0020;
constexpr uint16_t kPollReadNormal  = 0x0040;
constexpr uint16_t kPollWriteNormal = 0x0100;
constexpr uint16_t kPollPeerClosed  = 0x2000;
constexpr uint16_t kPollReadMask    = kPollRead | kPollReadNormal;
constexpr uint16_t kPollWriteMask   = kPollWrite | kPollWriteNormal;
constexpr uint16_t kPollAlways      = kPollError | kPollHangup | kPollInvalid;

/**
 * @brief One pollfd as encoded across the syscall boundary.
 */
struct PollEntry {
    /**
     * @brief User descriptor, negative to ignore this entry.
     */
    int32_t fd_;

    /**
     * @brief Requested events.
     */
    uint16_t events_;

    /**
     * @brief Observed events.
     */
    uint16_t result_;
};

}  // namespace XOS::MiniOS::Abi

#endif
