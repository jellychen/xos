/**
 * @file terminal.cc
 * @brief Shared terminal discipline for canonical input, timed reads and POSIX job signals.
 */

#include "process/terminal.h"

#include "process/epoll.h"

#include "process/terminal-state.h"
#include "process/pty.h"

#include "abi/file.h"
#include "abi/signal.h"
#include "abi/syscall.h"
#include "abi/terminal.h"
#include "arch/arm-common/virt-interrupt.h"
#include "arch/arm64/clock.h"
#include "arch/platform.h"
#include "process/descriptor.h"
#include "process/io-wait.h"
#include "net/local-socket.h"
#include "process/pipe.h"
#include "process/process.h"
#include "process/signal.h"
#include "process/task.h"
#include "process/thread.h"

namespace XOS::MiniOS::Detail {

namespace {

using namespace Abi;

/*
 * Extra queue bits record canonical line boundaries and one-shot empty EOF.
 */
constexpr unsigned kLineEnd      = 0x100;
constexpr unsigned kEmptyEof     = 0x200;
constexpr unsigned kTransferSize = 256;
constexpr unsigned kSigInterrupt = 2;
constexpr unsigned kSigQuit      = 3;
constexpr unsigned kSigSuspend   = 20;
constexpr unsigned kSigTtin      = 21;
constexpr unsigned kSigTtou      = 22;
constexpr uint32_t kLineControl  = 0010002 | 0000060 | 0000200;

constinit Terminal g_terminal{};

/**
 * @brief Drops readable input and the uncommitted line.
 */
void FlushInput(Terminal& terminal) noexcept {
    terminal.head_       = 0;
    terminal.count_      = 0;
    terminal.pending_    = 0;
    terminal.input_tick_ = 0;
}

/**
 * @brief Tests a local mode.
 * @param terminal Target line discipline.
 * @param mask Terminal local flag.
 * @return True when the flag is set.
 */
bool HasMode(const Terminal& terminal, unsigned mask) noexcept {
    return (terminal.attributes_.local_ & mask) != 0;
}

/**
 * @brief Enqueues a data byte or line delimiter after checking capacity.
 * @param terminal Target line discipline.
 * @param entry Byte with optional input record flags.
 */
void Queue(Terminal& terminal, unsigned entry) noexcept {
    if (terminal.count_ < kInputCapacity) {
        const unsigned index   = (terminal.head_ + terminal.count_) % kInputCapacity;
        terminal.input_[index] = static_cast<uint16_t>(entry);
        ++terminal.count_;
        terminal.input_tick_ = CounterNow();
    }
}

/**
 * @brief Completes a canonical record or makes the current line readable in raw mode.
 * @param terminal Target line discipline.
 * @param boundary True to finish one canonical line.
 * @param eof True for the canonical EOF control character.
 */
void CommitLine(Terminal& terminal, bool boundary, bool eof = false) noexcept {
    if (terminal.pending_ == 0 && eof) {
        Queue(terminal, kEmptyEof);
    }
    for (unsigned index = 0; index < terminal.pending_; ++index) {
        const bool last = boundary && index == terminal.pending_ - 1;
        Queue(terminal, terminal.line_[index] | (last ? kLineEnd : 0));
    }
    terminal.pending_ = 0;
}

/**
 * @brief Writes a terminal byte with optional newline translation.
 * @param terminal Target line discipline.
 * @param terminal Destination line discipline.
 * @param byte Byte to transmit.
 * @return True if the sink accepted the complete sequence.
 */
bool Put(const Terminal& terminal, uint8_t byte) noexcept {
    constexpr unsigned translate = kOutputPost | kOutputNlToCrNl;
    const uint8_t      bytes[]   = {'\r', byte};
    if (byte == '\n' && (terminal.attributes_.output_ & translate) == translate) {
        return terminal.emit_(terminal.sink_, bytes, 2);
    }

    return terminal.emit_(terminal.sink_, bytes + 1, 1);
}

/**
 * @brief Detects configured editing or signal characters. Zero is disabled.
 * @param terminal Target line discipline.
 * @param index Control character index.
 * @param byte Received byte.
 * @return True for a non-disabled character match.
 */
bool IsChar(const Terminal& terminal, unsigned index, uint8_t byte) noexcept {
    return byte != 0 && terminal.attributes_.chars_[index] == byte;
}

/**
 * @brief Handles a line-generated signal before the character can enter the input queue.
 * @param terminal Target line discipline.
 * @param byte Transformed input byte.
 * @return True if the line discipline consumed a signal character.
 */
bool InterpretSignal(Terminal& terminal, uint8_t byte) noexcept {
    if (!HasMode(terminal, kLocalSignals)) {
        return false;
    }
    unsigned signal = 0;
    if (IsChar(terminal, kInterruptChar, byte)) {
        signal = kSigInterrupt;
    } else if (IsChar(terminal, kQuitChar, byte)) {
        signal = kSigQuit;
    } else if (IsChar(terminal, kSuspendChar, byte)) {
        signal = kSigSuspend;
    }
    if (signal == 0) {
        return false;
    }
    if (!HasMode(terminal, kLocalNoFlush)) {
        FlushInput(terminal);
    }
    SignalTerminalGroup(terminal.session_, terminal.foreground_, signal);
    return true;
}

/**
 * @brief Applies canonical erase, kill, EOF and end-of-line rules.
 * @param terminal Target line discipline.
 * @param byte Input not consumed by a signal character.
 */
void ReceiveCanonical(Terminal& terminal, uint8_t byte) noexcept {
    if (IsChar(terminal, kEraseChar, byte)) {
        if (terminal.pending_ != 0) {
            --terminal.pending_;
            if (HasMode(terminal, kLocalEcho)) {
                if (HasMode(terminal, kLocalEchoErase)) {
                    Put(terminal, '\b');
                    Put(terminal, ' ');
                    Put(terminal, '\b');
                } else {
                    Put(terminal, byte);
                }
            }
        }
        return;
    }
    if (IsChar(terminal, kKillChar, byte)) {
        terminal.pending_ = 0;
        if (HasMode(terminal, kLocalEcho)) {
            Put(terminal, HasMode(terminal, kLocalEchoKill) ? '\n' : byte);
        }
        return;
    }
    if (IsChar(terminal, kEofChar, byte)) {
        CommitLine(terminal, true, true);
        return;
    }

    const bool end = byte == '\n' || IsChar(terminal, kEolChar, byte) ||
                     (HasMode(terminal, kLocalExtended) && IsChar(terminal, kSecondEolChar, byte));

    /*
     * Leave room for the line terminator even when the user types a full line.
     */
    if (terminal.count_ + terminal.pending_ >= kInputCapacity - (end ? 0 : 1)) {
        return;
    }
    terminal.line_[terminal.pending_++] = byte;
    if (HasMode(terminal, kLocalEcho) || (byte == '\n' && HasMode(terminal, kLocalEchoNl))) {
        Put(terminal, byte);
    }
    if (end) {
        CommitLine(terminal, true);
    }
}

/**
 * @brief Applies input translations and routes one byte through the configured discipline.
 * @param terminal Target line discipline.
 * @param byte Received serial or pseudoterminal input byte.
 */
void ReceiveByte(Terminal& terminal, uint8_t byte) noexcept {
    const unsigned input = terminal.attributes_.input_;
    if ((input & kInputStrip) != 0) {
        byte &= 0x7f;
    }
    if (byte == '\r') {
        if ((input & kInputIgnoreCr) != 0) {
            return;
        }
        if ((input & kInputCrToNl) != 0) {
            byte = '\n';
        }
    } else if (byte == '\n' && (input & kInputNlToCr) != 0) {
        byte = '\r';
    }
    if (InterpretSignal(terminal, byte)) {
        return;
    }
    if (HasMode(terminal, kLocalCanonical)) {
        ReceiveCanonical(terminal, byte);
    } else {
        Queue(terminal, byte);
        if (HasMode(terminal, kLocalEcho)) {
            Put(terminal, byte);
        }
    }
}

/**
 * @brief Enforces controlling-terminal access when the caller is in a background group.
 * @param terminal Target line discipline.
 * @param thread Thread requesting terminal I/O or a settings change.
 * @param signal SIGTTIN or SIGTTOU.
 * @return Zero when allowed, EIO or the internal I/O wait marker.
 */
int BackgroundAccess(const Terminal& terminal, Thread& thread, unsigned signal) noexcept {
    const Process& process = *thread.process_;
    if (process.session_ != terminal.session_ || process.group_ == terminal.foreground_) {
        return 0;
    }
    if ((thread.signal_mask_ & SignalBit(signal)) != 0 || IgnoresSignal(process, signal)) {
        return signal == kSigTtou ? 0 : -kIo;
    }
    if (IsOrphanedGroup(process)) {
        return -kIo;
    }
    SignalTerminalGroup(process.session_, process.group_, signal);
    return kWaitForIo;
}

/**
 * @brief Applies the four POSIX noncanonical completion rules.
 * @param terminal Target line discipline.
 * @param thread Caller holding the current deadline.
 * @param limit Greatest number of bytes this read can return.
 * @return True when a raw read can complete now.
 */
bool RawReadReady(const Terminal& terminal, Thread& thread, size_t limit) noexcept {
    const auto&    chars       = terminal.attributes_.chars_;
    const unsigned minimum     = chars[kMinChar] < limit ? chars[kMinChar] : limit;
    const unsigned deciseconds = chars[kTimeChar];
    const unsigned count       = terminal.count_;
    if (deciseconds == 0) {
        return count >= minimum;
    }
    if ((minimum == 0 && count != 0) || (minimum != 0 && count >= minimum)) {
        return true;
    }
    if (minimum != 0 && count == 0) {
        thread.deadline_ = 0;
        return false;
    }

    const uint64_t now      = CounterNow();
    const uint64_t interval = (CounterInterval(deciseconds) + 9) / 10;
    if (thread.deadline_ == 0) {
        thread.deadline_ = now + interval;
    } else if (minimum != 0 && terminal.input_tick_ + interval > thread.deadline_) {
        thread.deadline_ = terminal.input_tick_ + interval;
    }
    return now >= thread.deadline_;
}

/**
 * @brief Counts bytes visible through the current input mode.
 * @param terminal Target line discipline.
 * @return Readable data byte count, excluding empty EOF records.
 */
unsigned ReadableBytes(const Terminal& terminal) noexcept {
    unsigned bytes = 0;
    for (unsigned index = 0; index < terminal.count_; ++index) {
        bytes += terminal.input_[(terminal.head_ + index) % kInputCapacity] != kEmptyEof;
    }
    return bytes;
}

/**
 * @brief Installs new terminal settings without discarding unread data implicitly.
 * @param terminal Target line discipline.
 * @param attributes Validated attributes.
 * @param flush True when TCSETSF requested input discard.
 */
void SetAttributes(Terminal& terminal, const TerminalAttributes& attributes, bool flush) noexcept {
    if (flush) {
        FlushInput(terminal);
    } else if (HasMode(terminal, kLocalCanonical) && (attributes.local_ & kLocalCanonical) == 0) {
        CommitLine(terminal, false);

        /*
         * A canonical EOF is an input action, not a byte that survives into raw mode.
         */
        unsigned retained = 0;
        for (unsigned index = 0; index < terminal.count_; ++index) {
            const unsigned entry = terminal.input_[(terminal.head_ + index) % kInputCapacity];
            if (entry != kEmptyEof) {
                terminal.input_[(terminal.head_ + retained++) % kInputCapacity] =
                    static_cast<uint8_t>(entry);
            }
        }
        terminal.count_ = retained;
    }
    terminal.attributes_ = attributes;
    WakeIo();
}

}  // namespace

/**
 * @brief Initializes default serial byte mode or interactive pseudoterminal mode.
 * @param terminal Line discipline to reset.
 * @param pseudo True for a pseudoterminal.
 */
void InitializeLine(Terminal& terminal, bool pseudo) noexcept {
    FlushInput(terminal);
    terminal.session_     = 0;
    terminal.foreground_  = 0;
    terminal.geometry_[0] = 24;
    terminal.geometry_[1] = 80;
    terminal.geometry_[2] = 0;
    terminal.geometry_[3] = 0;
    terminal.attributes_  = {
        pseudo ? kInputCrToNl : 0,
        kOutputPost | kOutputNlToCrNl,
        kLineControl,
        pseudo ? kLocalSignals | kLocalCanonical | kLocalEcho | kLocalEchoErase | kLocalEchoKill |
                     kLocalExtended
               : 0,
        0,
        {3, 28, 127, 21, 4, 0, 1, 0, 17, 19, 26}
    };
}

/**
 * @brief Attaches the UART to an initial user process and its foreground group.
 * @param leader Session leader and initial foreground group ID.
 */
void BeginTerminalSession(unsigned leader) noexcept {
    InitializeLine(g_terminal, false);
    g_terminal.session_    = leader;
    g_terminal.foreground_ = leader;
    g_terminal.emit_       = [](void*, const uint8_t* bytes, size_t count) noexcept {
        for (size_t index = 0; index < count; ++index) {
            WriteConsoleByte(bytes[index]);
        }
        return true;
    };
    ArmConsoleInterrupt();
}

/**
 * @brief Gets the session controlling the serial console.
 * @return Session ID or zero when the kernel shell owns the console.
 */
unsigned SerialSession() noexcept {
    return g_terminal.session_;
}

/**
 * @brief Receives a device byte and applies the active line settings.
 * @param terminal Destination line discipline.
 * @param byte Byte from the input device or master.
 */
void ReceiveLineByte(Terminal& terminal, uint8_t byte) noexcept {
    ReceiveByte(terminal, byte);
}

/**
 * @brief Tests whether at least one input byte can be accepted.
 * @param terminal Destination line discipline.
 * @return True when input has queue space.
 */
bool LineAcceptsInput(const Terminal& terminal) noexcept {
    return terminal.count_ < kInputCapacity;
}

/**
 * @brief Releases the terminal before the kernel shell resumes.
 */
void EndTerminalSession() noexcept {
    g_terminal.session_    = 0;
    g_terminal.foreground_ = 0;
    FlushInput(g_terminal);
}

/**
 * @brief Consumes a bounded UART batch while a user session owns the console.
 */
void ReceiveTerminalInterrupt() noexcept {
    if (g_terminal.session_ == 0) {
        return;
    }
    unsigned received = 0;
    for (; received < kTransferSize; ++received) {
        const int value = TryReadConsoleByte();
        if (value < 0) {
            break;
        }
        ReceiveByte(g_terminal, static_cast<uint8_t>(value));
    }
    ArmConsoleInterrupt();
    if (received != 0) {
        WakeIo();
    }
}

/**
 * @brief Checks canonical records or noncanonical read thresholds.
 * @param terminal Source line discipline.
 * @return True when a read is ready.
 */
bool LineReadable(const Terminal& terminal) noexcept {
    if (HasMode(terminal, kLocalCanonical)) {
        return terminal.count_ != 0;
    }

    const auto&    chars     = terminal.attributes_.chars_;
    const unsigned threshold = chars[kTimeChar] == 0 && chars[kMinChar] != 0 ? chars[kMinChar] : 1;
    return terminal.count_ >= threshold;
}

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
int64_t ReadLineInput(
    Terminal&        terminal,
    Thread&          thread,
    uintptr_t        output,
    size_t           size,
    bool             nonblocking,
    bool             hungUp,
    const IoVectors* vectors,
    unsigned         entries) noexcept {
    if (size == 0 || (hungUp && terminal.count_ == 0)) {
        return 0;
    }
    if (const int status = BackgroundAccess(terminal, thread, kSigTtin); status != 0) {
        return status;
    }

    const bool   canonical = HasMode(terminal, kLocalCanonical);
    const size_t limit     = size < kTransferSize ? size : kTransferSize;
    const bool   ready = canonical || nonblocking || hungUp ? terminal.count_ != 0
                                                            : RawReadReady(terminal, thread, limit);
    if (!ready) {
        return nonblocking ? -kAgain : kWaitForIo;
    }

    uint8_t  bytes[kTransferSize];
    size_t   copied = 0;
    unsigned used   = 0;
    while (used < terminal.count_ && copied < limit) {
        const unsigned entry = terminal.input_[(terminal.head_ + used) % kInputCapacity];
        if (entry == kEmptyEof) {
            used += copied == 0;
            break;
        }
        ++used;
        bytes[copied++] = static_cast<uint8_t>(entry);
        if (canonical && (entry & kLineEnd) != 0) {
            break;
        }
    }
    if (vectors ? !ScatterInput(thread.process_->space_, *vectors, entries, bytes, copied)
                : !thread.process_->space_.Write(output, bytes, copied)) {
        return -kFault;
    }

    terminal.head_ = (terminal.head_ + used) % kInputCapacity;
    terminal.count_ -= used;
    return copied;
}

/**
 * @brief Routes user output through the terminal settings.
 * @param terminal Destination line discipline.
 * @param thread Calling thread.
 * @param input User source.
 * @param size Requested bytes.
 * @param nonblocking True for O_NONBLOCK.
 * @return Consumed byte count, a negative error or the I/O wait marker.
 */
int64_t WriteLineOutput(
    Terminal& terminal,
    Thread&   thread,
    uintptr_t input,
    size_t    size,
    bool      nonblocking) noexcept {
    if (size == 0) {
        return 0;
    }
    if (HasMode(terminal, kLocalStopOutput)) {
        if (const int status = BackgroundAccess(terminal, thread, kSigTtou); status != 0) {
            return status;
        }
    }
    uint8_t      bytes[kTransferSize];
    const size_t length = size < sizeof(bytes) ? size : sizeof(bytes);
    if (!thread.process_->space_.Read(bytes, input, length)) {
        return -kFault;
    }
    size_t index = 0;
    while (index < length && Put(terminal, bytes[index])) {
        ++index;
    }
    return index != 0 ? static_cast<int64_t>(index) : (nonblocking ? -kAgain : kWaitForIo);
}

/**
 * @brief Queries whether a terminal descriptor can be read.
 * @return Readable byte sequence or canonical EOF is pending.
 */
bool TerminalReadable() noexcept {
    ReceiveTerminalInterrupt();
    return LineReadable(g_terminal);
}

/**
 * @brief Routes a process descriptor's read to the terminal.
 * @param thread Calling thread and owner of the restartable timeout.
 * @param output Writable user buffer.
 * @param size Requested byte count.
 * @param nonblocking True for a descriptor with O_NONBLOCK.
 * @param vectors Optional scatter destinations for a terminal read.
 * @param entries Number of scatter destinations, zero for scalar I/O.
 * @return Bytes copied, EOF, a negative error or the internal I/O wait marker.
 */
int64_t ReadTerminal(
    Thread&          thread,
    uintptr_t        output,
    size_t           size,
    bool             nonblocking,
    const IoVectors* vectors,
    unsigned         entries) noexcept {
    ReceiveTerminalInterrupt();
    return ReadLineInput(g_terminal, thread, output, size, nonblocking, false, vectors, entries);
}

/**
 * @brief Sends process bytes through the terminal output discipline.
 * @param thread Calling thread.
 * @param input Source user buffer.
 * @param size Number of bytes to send.
 * @return Bytes consumed, an error or the internal I/O wait marker.
 */
int64_t WriteTerminal(Thread& thread, uintptr_t input, size_t size) noexcept {
    return WriteLineOutput(g_terminal, thread, input, size, false);
}

/**
 * @brief Applies line discipline and window ioctls.
 * @param terminal Target line discipline.
 * @param thread Calling thread.
 * @param request Terminal ioctl number.
 * @param value User pointer or immediate argument.
 * @param master True when invoked through the pseudoterminal master.
 * @return Zero, a negative error or the I/O wait marker.
 */
int64_t ControlLine(
    Terminal& terminal,
    Thread&   thread,
    uint64_t  request,
    uintptr_t value,
    bool      master) noexcept {
    Process&      process = *thread.process_;
    AddressSpace& space   = process.space_;
    if (request == kTcGet) {
        return space.Write(value, &terminal.attributes_, sizeof(TerminalAttributes)) ? 0 : -kFault;
    }
    if (request == kTtyGetSize) {
        return space.Write(value, terminal.geometry_, sizeof(terminal.geometry_)) ? 0 : -kFault;
    }
    if (request == kTtySetSize) {
        uint16_t geometry[4];
        if (!space.Read(geometry, value, sizeof(geometry))) {
            return -kFault;
        }
        bool changed = false;
        for (unsigned index = 0; index < 4; ++index) {
            changed |= terminal.geometry_[index] != geometry[index];
            terminal.geometry_[index] = geometry[index];
        }
        if (changed && terminal.session_ != 0) {
            constexpr unsigned kSigWinch = 28;
            SignalTerminalGroup(terminal.session_, terminal.foreground_, kSigWinch);
        }
        return 0;
    }
    if (request == kTtyBytes) {
        const int bytes = static_cast<int>(ReadableBytes(terminal));
        return space.Write(value, &bytes, sizeof(bytes)) ? 0 : -kFault;
    }
    if (request == kTtyGetGroup || request == kTtyGetSession || request == kTtySetGroup) {
        if (terminal.session_ == 0 || (!master && process.session_ != terminal.session_)) {
            return -kNotTty;
        }
        if (request != kTtySetGroup) {
            const unsigned id = request == kTtyGetGroup ? terminal.foreground_ : terminal.session_;
            return space.Write(value, &id, sizeof(id)) ? 0 : -kFault;
        }
        if (process.session_ != terminal.session_) {
            return -kNotTty;
        }
        if (const int status = BackgroundAccess(terminal, thread, kSigTtou); status != 0) {
            return status;
        }
        int group;
        if (!space.Read(&group, value, sizeof(group))) {
            return -kFault;
        }
        if (group <= 0) {
            return -kInvalid;
        }
        if (!TerminalGroupExists(terminal.session_, static_cast<unsigned>(group))) {
            return -kPermission;
        }

        terminal.foreground_ = static_cast<unsigned>(group);
        WakeIo();
        return 0;
    }

    if (request != kTcSet && request != kTcSetDrain && request != kTcSetFlush &&
        request != kTcFlush && request != kTcBreak) {
        return -kNotTty;
    }
    if (const int status = BackgroundAccess(terminal, thread, kSigTtou); status != 0) {
        return status;
    }
    if (request == kTcFlush) {
        if (value > 2) {
            return -kInvalid;
        }
        if (value != 1) {
            FlushInput(terminal);
            WakeIo();
        }
        return 0;
    }
    if (request == kTcBreak) {
        if (value != 1) {
            return -kUnsupported;
        }
        if (&terminal == &g_terminal) {
            DrainVirtConsole();
        }
        return 0;
    }

    TerminalAttributes attributes;
    if (!space.Read(&attributes, value, sizeof(attributes))) {
        return -kFault;
    }
    if (attributes.line_ != 0 ||
        (&terminal == &g_terminal && attributes.control_ != kLineControl)) {
        return -kUnsupported;
    }
    if (request != kTcSet && &terminal == &g_terminal) {
        DrainVirtConsole();
    }
    SetAttributes(terminal, attributes, request == kTcSetFlush);
    return 0;
}

/**
 * @brief Handles native and compatible serial terminal requests.
 * @param thread Calling thread.
 * @param args Descriptor number, request and scalar value or user pointer.
 * @return Zero, a negative ABI error or the internal I/O wait marker.
 */
int64_t ControlTerminal(Thread& thread, const uint64_t* args) noexcept {
    const Descriptor* slot = ResolveDescriptor(*thread.process_, args[0]);
    if (slot == nullptr) {
        return -kBadDescriptor;
    }
    if (slot->Get()->kind_ == DescriptorKind::LOCAL_SOCKET && args[1] == kTtyBytes) {
        const int available = static_cast<int>(LocalAvailable(*slot->Get(), true));
        return thread.process_->space_.Write(args[2], &available, sizeof(available)) ? 0 : -kFault;
    }
#if MINIOS_MODULE_epoll
    if (slot->Get()->kind_ == DescriptorKind::EPOLL) {
        return ControlEpollPolling(*thread.process_, *slot->Get(), args[1], args[2]);
    }
#endif

    const OpenDescription& description = *slot->Get();
    if (description.kind_ == DescriptorKind::PTY_MASTER ||
        description.kind_ == DescriptorKind::PTY_SLAVE) {
        return ControlPty(thread, description, args[1], args[2]);
    }
    if (description.kind_ != DescriptorKind::CONSOLE_IN &&
        description.kind_ != DescriptorKind::CONSOLE_OUT) {
        return -kNotTty;
    }
    if (args[1] == kTtyBytes || args[1] == kTcFlush || args[1] == kTcSet ||
        args[1] == kTcSetDrain || args[1] == kTcSetFlush) {
        ReceiveTerminalInterrupt();
    }
    return ControlLine(g_terminal, thread, args[1], args[2], false);
}

}  // namespace XOS::MiniOS::Detail
