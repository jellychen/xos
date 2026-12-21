/**
 * @file terminal-state.h
 * @brief Internal state and operations of a terminal line discipline.
 */

#ifndef MINIOS_PROCESS_TERMINAL_STATE_H
#define MINIOS_PROCESS_TERMINAL_STATE_H

#include "process/io-vector.h"

#include <stddef.h>

#include "abi/terminal.h"

namespace XOS::MiniOS::Detail {

struct Thread;

constexpr unsigned kInputCapacity = 1024;

/**
 * @brief State shared by the serial console and pseudoterminal slaves.
 */
struct Terminal {
    /**
     * @brief Active software line settings.
     */
    Abi::TerminalAttributes attributes_;

    /**
     * @brief Controlling session, or zero outside EL0.
     */
    unsigned session_;

    /**
     * @brief Foreground process group.
     */
    unsigned foreground_;

    /**
     * @brief Transmission paused by software flow control or an explicit stop.
     */
    bool stopped_;

    /**
     * @brief First readable queue entry.
     */
    unsigned head_;

    /**
     * @brief Readable entries, including EOF markers.
     */
    unsigned count_;

    /**
     * @brief Current uncommitted canonical line length.
     */
    unsigned pending_;

    /**
     * @brief Monotonic tick of the latest queued raw byte.
     */
    uint64_t input_tick_;

    /**
     * @brief Readable terminal input.
     */
    uint16_t input_[kInputCapacity];

    /**
     * @brief Current canonical line before commit.
     */
    uint8_t line_[kInputCapacity];

    /**
     * @brief Rows, columns, pixel width and pixel height.
     */
    uint16_t geometry_[4];

    /**
     * @brief Serializes an output sequence, or returns false when the sink is full.
     */
    bool (*emit_)(void*, const uint8_t*, size_t) noexcept;

    /**
     * @brief Opaque context for the output sink.
     */
    void* sink_;
};

/**
 * @brief Initializes default serial byte mode or interactive pseudoterminal mode.
 * @param terminal Line discipline to reset.
 * @param pseudo True for a pseudoterminal.
 */
void InitializeLine(Terminal& terminal, bool pseudo) noexcept;

/**
 * @brief Receives a device byte and applies the active line settings.
 * @param terminal Destination line discipline.
 * @param byte Byte from the input device or master.
 */
void ReceiveLineByte(Terminal& terminal, uint8_t byte) noexcept;

/**
 * @brief Tests whether at least one input byte can be accepted.
 * @param terminal Destination line discipline.
 * @return True when input has queue space.
 */
[[nodiscard]] bool LineAcceptsInput(const Terminal& terminal) noexcept;

/**
 * @brief Checks canonical records or noncanonical read thresholds.
 * @param terminal Source line discipline.
 * @return True when a read is ready.
 */
[[nodiscard]] bool LineReadable(const Terminal& terminal) noexcept;

/**
 * @brief Reads from a terminal's input queue.
 * @param terminal Source line discipline.
 * @param thread Calling thread and timeout state.
 * @param output User destination.
 * @param size Requested bytes.
 * @param nonblocking True for O_NONBLOCK.
 * @param hungUp True when no further input can arrive.
 * @param vectors Optional scatter destinations for a terminal read.
 * @param entries Number of scatter destinations, zero for scalar I/O.
 * @return Read byte count, EOF, a negative error or the I/O wait marker.
 */
[[nodiscard]] int64_t ReadLineInput(
    Terminal&        terminal,
    Thread&          thread,
    uintptr_t        output,
    size_t           size,
    bool             nonblocking,
    bool             hungUp  = false,
    const IoVectors* vectors = nullptr,
    unsigned         entries = 0) noexcept;

/**
 * @brief Routes user output through the terminal settings.
 * @param terminal Destination line discipline.
 * @param thread Calling thread.
 * @param input User source.
 * @param size Requested bytes.
 * @param nonblocking True for O_NONBLOCK.
 * @return Consumed byte count, a negative error or the I/O wait marker.
 */
[[nodiscard]] int64_t WriteLineOutput(
    Terminal& terminal,
    Thread&   thread,
    uintptr_t input,
    size_t    size,
    bool      nonblocking) noexcept;

/**
 * @brief Applies line discipline and window ioctls.
 * @param terminal Target line discipline.
 * @param thread Calling thread.
 * @param request Terminal ioctl number.
 * @param value User pointer or immediate argument.
 * @param master True when invoked through the pseudoterminal master.
 * @return Zero, a negative error or the I/O wait marker.
 */
[[nodiscard]] int64_t ControlLine(
    Terminal& terminal,
    Thread&   thread,
    uint64_t  request,
    uintptr_t value,
    bool      master) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
