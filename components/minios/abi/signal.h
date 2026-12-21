/**
 * @file signal.h
 * @brief Fixed-width signal actions and flags shared with compatibility AArch64 userspace.
 */

#ifndef MINIOS_ABI_SIGNAL_H
#define MINIOS_ABI_SIGNAL_H

#include <stddef.h>
#include <stdint.h>

namespace XOS::MiniOS::Abi {

constexpr unsigned kSignalCount         = 64;
constexpr unsigned kFirstRealtimeSignal = 32;
constexpr unsigned kRealtimeQueueDepth  = 32;
constexpr size_t   kSignalInfoSize      = 128;
constexpr size_t   kQueuedValueOffset   = 24;
constexpr int      kSiMessageQueue      = -3;
constexpr int      kSiQueue             = -1;
constexpr unsigned kSigIll              = 4;
constexpr unsigned kSigBus              = 7;
constexpr unsigned kSigKill             = 9;
constexpr unsigned kSigSegv             = 11;
constexpr unsigned kSigCpuTime          = 24;
constexpr unsigned kSigFileSize         = 25;
constexpr unsigned kSigPipe             = 13;
constexpr unsigned kSigChild            = 17;
constexpr unsigned kSigContinue         = 18;
constexpr unsigned kSigStop             = 19;
constexpr unsigned kSigTerminalOutput   = 22;
constexpr unsigned kSigUrgent           = 23;
constexpr unsigned kSigWindow           = 28;
constexpr int      kSiThread            = -6;

constexpr uint64_t kSigIgnore          = 1;
constexpr uint64_t kSaNoChildStop      = 1;
constexpr uint64_t kSaNoChildWait      = 2;
constexpr uint64_t kSaSigInfo          = 4;
constexpr uint64_t kSaRestorer         = 0x04000000;
constexpr uint64_t kSaOnStack          = 0x08000000;
constexpr uint64_t kSaRestart          = 0x10000000;
constexpr uint64_t kSaNodefer          = 0x40000000;
constexpr uint64_t kSaResetHand        = 0x80000000;
constexpr uint64_t kUnblockableSignals = (1ull << (kSigKill - 1)) | (1ull << (kSigStop - 1));

/**
 * @brief Calculates the new blocked set for a validated signal-mask operation.
 * @param operation Zero to block, one to unblock or two to replace the mask.
 * @param previous Calling thread's current mask.
 * @param incoming Mask imported before publishing the previous value to the caller.
 * @return Updated mask with the two unmaskable signals removed.
 */
[[nodiscard]] constexpr uint64_t
UpdatedSignalMask(unsigned operation, uint64_t previous, uint64_t incoming) noexcept {
    if (operation == 0) {
        incoming |= previous;
    } else if (operation == 1) {
        incoming = previous & ~incoming;
    }
    return incoming & ~kUnblockableSignals;
}

/**
 * @brief AArch64 kernel sigaction layout, also used by MiniOS's libc shim.
 */
struct SignalAction {
    /**
     * @brief Default zero, ignore one or a user function address.
     */
    uint64_t handler_;

    /**
     * @brief SA_* policy bits.
     */
    uint64_t flags_;

    /**
     * @brief Optional user signal-return entry.
     */
    uint64_t restorer_;

    /**
     * @brief Additional signals blocked during the handler.
     */
    uint64_t mask_;
};

static_assert(sizeof(SignalAction) == 32);

}  // namespace XOS::MiniOS::Abi

#endif
