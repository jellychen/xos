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
constexpr unsigned kTcFlow            = 0x540a;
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
 * Native identity and access requests. Negative tags distinguish the two
 * unnumbered devices from a subsidiary terminal with a nonnegative unit.
 */
constexpr unsigned kTtyIdentity       = 0x4d540001;
constexpr unsigned kTtyGrant          = 0x4d540002;
constexpr unsigned kControlGetGroup   = 0x4d540003;
constexpr unsigned kControlSetGroup   = 0x4d540004;
constexpr unsigned kControlGetSession = 0x4d540005;
constexpr int      kSerialIdentity    = -2;
constexpr int      kMasterIdentity    = -1;

/*
 * Implemented input, output and local modes.
 */
constexpr unsigned kInputStrip      = 0000040;
constexpr unsigned kInputNlToCr     = 0000100;
constexpr unsigned kInputIgnoreCr   = 0000200;
constexpr unsigned kInputCrToNl     = 0000400;
constexpr unsigned kInputOutputFlow = 0002000;
constexpr unsigned kInputAnyRestart = 0004000;
constexpr unsigned kOutputPost      = 0000001;
constexpr unsigned kOutputNlToCrNl  = 0000004;
constexpr unsigned kOutputCrToNl    = 0000010;
constexpr unsigned kBaudMask        = 0010017;
constexpr unsigned kInputShift      = 16;
constexpr unsigned kLocalSignals    = 0000001;
constexpr unsigned kLocalCanonical  = 0000002;
constexpr unsigned kLocalEcho       = 0000010;
constexpr unsigned kLocalEchoErase  = 0000020;
constexpr unsigned kLocalEchoKill   = 0000040;
constexpr unsigned kLocalEchoNl     = 0000100;
constexpr unsigned kLocalNoFlush    = 0000200;
constexpr unsigned kLocalStopOutput = 0000400;
constexpr unsigned kLocalExtended   = 0100000;

/**
 * @brief Accepts the baud values exported by the native terminal header.
 * @param speed One unshifted input or output speed field.
 * @return True for a standard or supported extended speed.
 */
constexpr bool ValidSpeed(unsigned speed) noexcept {
    return speed <= 0000017 || speed == 0010001 || speed == 0010002;
}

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
constexpr unsigned kStartChar     = 8;
constexpr unsigned kStopChar      = 9;
constexpr unsigned kSuspendChar   = 10;
constexpr unsigned kEolChar       = 11;
constexpr unsigned kSecondEolChar = 16;
constexpr unsigned kControlChars  = 19;

/**
 * @brief Line settings shared by native calls and the AArch64 compatibility ABI.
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
