/**
 * @file terminal.h
 * @brief Serial terminal ioctl requests and the AArch64 compatibility termios wire layout.
 */

#ifndef MINIOS_ABI_TERMINAL_H
#define MINIOS_ABI_TERMINAL_H

#include <stdint.h>

namespace XOS::MiniOS::Abi {

/*
 * Terminal requests shared by the native libc shim and compatibility AArch64.
 */
constexpr unsigned kTcGet             = 0x5401;
constexpr unsigned kTcSet             = 0x5402;
constexpr unsigned kTcSetDrain        = 0x5403;
constexpr unsigned kTcSetFlush        = 0x5404;
constexpr unsigned kTcBreak           = 0x5409;
constexpr unsigned kTcFlush           = 0x540b;
constexpr unsigned kTtySetControlling = 0x540e;
constexpr unsigned kTtyGetGroup       = 0x540f;
constexpr unsigned kTtySetGroup       = 0x5410;
constexpr unsigned kTtyGetSize        = 0x5413;
constexpr unsigned kTtySetSize        = 0x5414;
constexpr unsigned kTtyPtyNumber      = 0x80045430;
constexpr unsigned kTtyPtyLock        = 0x40045431;
constexpr unsigned kTtyPtyPeer        = 0x5441;
constexpr unsigned kTtyBytes          = 0x541b;
constexpr unsigned kTtyGetSession     = 0x5429;

/*
 * Implemented input, output and local modes.
 */
constexpr unsigned kInputStrip      = 0000040;
constexpr unsigned kInputNlToCr     = 0000100;
constexpr unsigned kInputIgnoreCr   = 0000200;
constexpr unsigned kInputCrToNl     = 0000400;
constexpr unsigned kOutputPost      = 0000001;
constexpr unsigned kOutputNlToCrNl  = 0000004;
constexpr unsigned kLocalSignals    = 0000001;
constexpr unsigned kLocalCanonical  = 0000002;
constexpr unsigned kLocalEcho       = 0000010;
constexpr unsigned kLocalEchoErase  = 0000020;
constexpr unsigned kLocalEchoKill   = 0000040;
constexpr unsigned kLocalEchoNl     = 0000100;
constexpr unsigned kLocalNoFlush    = 0000200;
constexpr unsigned kLocalStopOutput = 0000400;
constexpr unsigned kLocalExtended   = 0100000;

/*
 * Indices into the compatibility kernel's nineteen control-character slots.
 */
constexpr unsigned kInterruptChar = 0;
constexpr unsigned kQuitChar      = 1;
constexpr unsigned kEraseChar     = 2;
constexpr unsigned kKillChar      = 3;
constexpr unsigned kEofChar       = 4;
constexpr unsigned kTimeChar      = 5;
constexpr unsigned kMinChar       = 6;
constexpr unsigned kSuspendChar   = 10;
constexpr unsigned kEolChar       = 11;
constexpr unsigned kSecondEolChar = 16;
constexpr unsigned kControlChars  = 19;

/**
 * @brief Serial terminal attributes copied across the AArch64 syscall boundary.
 */
struct TerminalAttributes {
    /**
     * @brief Input byte transformations.
     */
    uint32_t input_;

    /**
     * @brief Output byte transformations.
     */
    uint32_t output_;

    /**
     * @brief Fixed PL011 line settings.
     */
    uint32_t control_;

    /**
     * @brief Line discipline options.
     */
    uint32_t local_;

    /**
     * @brief Line discipline number, zero for the built-in discipline.
     */
    uint8_t line_;

    /**
     * @brief Terminal control bytes.
     */
    uint8_t chars_[kControlChars];
};

static_assert(sizeof(TerminalAttributes) == 36);

}  // namespace XOS::MiniOS::Abi

#endif
