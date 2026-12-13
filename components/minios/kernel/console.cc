/**
 * @file console.cc
 * @brief UART-backed kernel output and interrupt-driven console input.
 */

#include "kernel/console.h"

#include "compat/driver/platform.h"

#include "arch/entry.h"
#if defined(__i386__) || defined(__x86_64__)
#include "arch/alarm.h"
#include "arch/foreground.h"
#endif
#include "arch/platform.h"
#if defined(MINIOS_HAS_POSIX)
#include "net/ipv4.h"
#endif

namespace XOS::MiniOS::Detail {

namespace {

constinit int g_bufferedByte = -1;

}  // namespace

bool HasConsoleByte() noexcept {
    if (g_bufferedByte < 0) {
        g_bufferedByte = TryReadConsoleByte();
    }
    return g_bufferedByte >= 0;
}

/**
 * @brief Reads one byte, arming the UART's level or edge interrupt only when empty.
 * @return Raw byte received.
 */
uint8_t ReadByte() noexcept {
    for (;;) {
#if defined(MINIOS_HAS_POSIX)
        static_cast<void>(PollNetwork());
#endif

        /*
         * IRQs stay masked outside the wait shim, so a pending byte cannot be consumed by an ISR.
         */
        if (HasConsoleByte()) {
            const auto byte = static_cast<uint8_t>(g_bufferedByte);
            g_bufferedByte  = -1;
            return byte;
        }

        /*
         * The interrupt handler masks the UART source. The FIFO retains input until the next read.
         */
        ArmConsoleInterrupt();
#if defined(__i386__) || defined(__x86_64__)

        /*
         * QEMU reports PCI eject requests even while the console has no input.
         */
        static_cast<void>(ArmKernelAlarm(40));
#endif
        MiniOSWaitForInterrupt();
#if defined(__i386__) || defined(__x86_64__)
        DisarmForegroundTimer();
        PollCompatBoard();
#endif
    }
}

/**
 * @brief Adds a carriage return before physical console line feeds.
 * @param character Character in the kernel's text stream.
 */
void WriteCharacter(char character) noexcept {
    if (character == '\n') {
        WriteConsoleByte('\r');
    }
    WriteConsoleByte(static_cast<uint8_t>(character));
}

/**
 * @brief Streams characters through the console formatting path.
 * @param text NUL-terminated text to emit.
 */
void WriteText(const char* text) noexcept {
    for (; *text != '\0'; ++text) {
        WriteCharacter(*text);
    }
}

/**
 * @brief Formats a decimal number with a fixed stack buffer.
 * @param value Value to format as unsigned base ten.
 */
void WriteNumber(uint32_t value) noexcept {
    /*
     * A uint32_t takes at most ten decimal digits. Write backward to avoid a second buffer.
     */
    char  digits[11];
    char* cursor = digits + sizeof(digits) - 1;
    *cursor      = '\0';
    do {
        *--cursor = static_cast<char>('0' + value % 10);
        value /= 10;
    } while (value != 0);
    WriteText(cursor);
}

}  // namespace XOS::MiniOS::Detail
