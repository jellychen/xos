/**
 * @file terminal.cc
 * @brief Serial line discipline for canonical input, timed reads and POSIX job signals.
 */

#include "process/terminal.h"

#include "abi/file.h"
#include "abi/signal.h"
#include "abi/syscall.h"
#include "abi/terminal.h"
#include "arch/arm-common/virt-interrupt.h"
#include "arch/arm64/clock.h"
#include "arch/platform.h"
#include "process/descriptor.h"
#include "process/pipe.h"
#include "process/process.h"
#include "process/signal.h"
#include "process/task.h"
#include "process/thread.h"

namespace XOS::MiniOS::Detail {
namespace {

using namespace Abi;

// Extra queue bits record canonical line boundaries and one-shot empty EOF.
constexpr unsigned kLineEnd       = 0x100;
constexpr unsigned kEmptyEof      = 0x200;
constexpr unsigned kInputCapacity = 1024;
constexpr unsigned kTransferSize  = 256;
constexpr unsigned kSigInterrupt  = 2;
constexpr unsigned kSigQuit       = 3;
constexpr unsigned kSigSuspend    = 20;
constexpr unsigned kSigTtin       = 21;
constexpr unsigned kSigTtou       = 22;
constexpr uint32_t kLineControl   = 0010002 | 0000060 | 0000200;

/**
 * @brief State of the single PL011 terminal.
 */
struct Terminal {
    /**
     * @brief Active software line settings.
     */
    TerminalAttributes attributes_;
    /**
     * @brief Controlling session, or zero outside EL0.
     */
    unsigned session_;
    /**
     * @brief Foreground process group.
     */
    unsigned foreground_;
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
};

constinit Terminal g_terminal{};

/**
 * @brief Drops readable input and the uncommitted line.
 */
void FlushInput() noexcept {
    g_terminal.head_       = 0;
    g_terminal.count_      = 0;
    g_terminal.pending_    = 0;
    g_terminal.input_tick_ = 0;
}

/**
 * @brief Tests a local mode.
 * @param mask Terminal local flag.
 * @return True when the flag is set.
 */
bool HasMode(unsigned mask) noexcept {
    return (g_terminal.attributes_.local_ & mask) != 0;
}

/**
 * @brief Enqueues a data byte or line delimiter after checking capacity.
 * @param entry Byte with optional input record flags.
 */
void Queue(unsigned entry) noexcept {
    if (g_terminal.count_ < kInputCapacity) {
        const unsigned index     = (g_terminal.head_ + g_terminal.count_) % kInputCapacity;
        g_terminal.input_[index] = static_cast<uint16_t>(entry);
        ++g_terminal.count_;
        g_terminal.input_tick_ = CounterNow();
    }
}

/**
 * @brief Completes a canonical record or makes the current line readable in raw mode.
 * @param boundary True to finish one canonical line.
 * @param eof True for the canonical EOF control character.
 */
void CommitLine(bool boundary, bool eof = false) noexcept {
    if (g_terminal.pending_ == 0 && eof) {
        Queue(kEmptyEof);
    }
    for (unsigned index = 0; index < g_terminal.pending_; ++index) {
        const bool last = boundary && index == g_terminal.pending_ - 1;
        Queue(g_terminal.line_[index] | (last ? kLineEnd : 0));
    }
    g_terminal.pending_ = 0;
}

/**
 * @brief Writes a terminal byte with optional newline translation.
 * @param byte Byte to transmit.
 */
void Put(uint8_t byte) noexcept {
    constexpr unsigned translate = kOutputPost | kOutputNlToCrNl;
    if (byte == '\n' && (g_terminal.attributes_.output_ & translate) == translate) {
        WriteConsoleByte('\r');
    }
    WriteConsoleByte(byte);
}

/**
 * @brief Detects configured editing or signal characters. Zero is disabled.
 * @param index Control character index.
 * @param byte Received byte.
 * @return True for a non-disabled character match.
 */
bool IsChar(unsigned index, uint8_t byte) noexcept {
    return byte != 0 && g_terminal.attributes_.chars_[index] == byte;
}

/**
 * @brief Handles a line-generated signal before the character can enter the input queue.
 * @param byte Transformed input byte.
 * @return True if the line discipline consumed a signal character.
 */
bool InterpretSignal(uint8_t byte) noexcept {
    if (!HasMode(kLocalSignals)) {
        return false;
    }
    unsigned signal = 0;
    if (IsChar(kInterruptChar, byte)) {
        signal = kSigInterrupt;
    } else if (IsChar(kQuitChar, byte)) {
        signal = kSigQuit;
    } else if (IsChar(kSuspendChar, byte)) {
        signal = kSigSuspend;
    }
    if (signal == 0) {
        return false;
    }
    if (!HasMode(kLocalNoFlush)) {
        FlushInput();
    }
    SignalTerminalGroup(g_terminal.session_, g_terminal.foreground_, signal);
    return true;
}

/**
 * @brief Applies canonical erase, kill, EOF and end-of-line rules.
 * @param byte Input not consumed by a signal character.
 */
void ReceiveCanonical(uint8_t byte) noexcept {
    if (IsChar(kEraseChar, byte)) {
        if (g_terminal.pending_ != 0) {
            --g_terminal.pending_;
            if (HasMode(kLocalEcho)) {
                if (HasMode(kLocalEchoErase)) {
                    Put('\b');
                    Put(' ');
                    Put('\b');
                } else {
                    Put(byte);
                }
            }
        }
        return;
    }
    if (IsChar(kKillChar, byte)) {
        g_terminal.pending_ = 0;
        if (HasMode(kLocalEcho)) {
            Put(HasMode(kLocalEchoKill) ? '\n' : byte);
        }
        return;
    }
    if (IsChar(kEofChar, byte)) {
        CommitLine(true, true);
        return;
    }
    const bool end = byte == '\n' || IsChar(kEolChar, byte) ||
                     (HasMode(kLocalExtended) && IsChar(kSecondEolChar, byte));
    // Leave room for the line terminator even when the user types a full line.
    if (g_terminal.count_ + g_terminal.pending_ >= kInputCapacity - (end ? 0 : 1)) {
        return;
    }
    g_terminal.line_[g_terminal.pending_++] = byte;
    if (HasMode(kLocalEcho) || (byte == '\n' && HasMode(kLocalEchoNl))) {
        Put(byte);
    }
    if (end) {
        CommitLine(true);
    }
}

/**
 * @brief Applies input translations and routes one byte through the configured discipline.
 * @param byte Received UART byte.
 */
void ReceiveByte(uint8_t byte) noexcept {
    const unsigned input = g_terminal.attributes_.input_;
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
    if (InterpretSignal(byte)) {
        return;
    }
    if (HasMode(kLocalCanonical)) {
        ReceiveCanonical(byte);
    } else {
        Queue(byte);
        if (HasMode(kLocalEcho)) {
            Put(byte);
        }
    }
}

/**
 * @brief Enforces controlling-terminal access when the caller is in a background group.
 * @param thread Thread requesting terminal I/O or a settings change.
 * @param signal SIGTTIN or SIGTTOU.
 * @return Zero when allowed, EIO or the internal I/O wait marker.
 */
int BackgroundAccess(Thread& thread, unsigned signal) noexcept {
    const Process& process = *thread.process_;
    if (process.session_ != g_terminal.session_ || process.group_ == g_terminal.foreground_) {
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
 * @param thread Caller holding the current deadline.
 * @param limit Greatest number of bytes this read can return.
 * @return True when a raw read can complete now.
 */
bool RawReadReady(Thread& thread, size_t limit) noexcept {
    const auto&    chars       = g_terminal.attributes_.chars_;
    const unsigned minimum     = chars[kMinChar] < limit ? chars[kMinChar] : limit;
    const unsigned deciseconds = chars[kTimeChar];
    const unsigned count       = g_terminal.count_;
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
    } else if (minimum != 0 && g_terminal.input_tick_ + interval > thread.deadline_) {
        thread.deadline_ = g_terminal.input_tick_ + interval;
    }
    return now >= thread.deadline_;
}

/**
 * @brief Counts bytes visible through the current input mode.
 * @return Readable data byte count, excluding empty EOF records.
 */
unsigned ReadableBytes() noexcept {
    unsigned bytes = 0;
    for (unsigned index = 0; index < g_terminal.count_; ++index) {
        bytes += g_terminal.input_[(g_terminal.head_ + index) % kInputCapacity] != kEmptyEof;
    }
    return bytes;
}

/**
 * @brief Installs new terminal settings without discarding unread data implicitly.
 * @param attributes Validated attributes.
 * @param flush True when TCSETSF requested input discard.
 */
void SetAttributes(const TerminalAttributes& attributes, bool flush) noexcept {
    if (flush) {
        FlushInput();
    } else if (HasMode(kLocalCanonical) && (attributes.local_ & kLocalCanonical) == 0) {
        CommitLine(false);
        // A canonical EOF is an input action, not a byte that survives into raw mode.
        unsigned retained = 0;
        for (unsigned index = 0; index < g_terminal.count_; ++index) {
            const unsigned entry = g_terminal.input_[(g_terminal.head_ + index) % kInputCapacity];
            if (entry != kEmptyEof) {
                g_terminal.input_[(g_terminal.head_ + retained++) % kInputCapacity] =
                    static_cast<uint8_t>(entry);
            }
        }
        g_terminal.count_ = retained;
    }
    g_terminal.attributes_ = attributes;
    WakeIo();
}

}  // namespace

/**
 * @brief Resets software settings and gives the first user group the terminal.
 * @param leader Session and foreground group ID.
 */
void BeginTerminalSession(unsigned leader) noexcept {
    FlushInput();
    g_terminal.session_    = leader;
    g_terminal.foreground_ = leader;
    // The bundled shell does its own raw input and echo. Programs can opt into canonical mode.
    g_terminal.attributes_ = {
        0,
        kOutputPost | kOutputNlToCrNl,
        kLineControl,
        0,
        0,
        {3, 28, 127, 21, 4, 0, 1, 0, 17, 19, 26}
    };
    ArmConsoleInterrupt();
}

/**
 * @brief Discards session-owned input when returning to the kernel shell.
 */
void EndTerminalSession() noexcept {
    g_terminal.session_    = 0;
    g_terminal.foreground_ = 0;
    FlushInput();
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
        ReceiveByte(static_cast<uint8_t>(value));
    }
    ArmConsoleInterrupt();
    if (received != 0) {
        WakeIo();
    }
}

/**
 * @brief Reports read readiness for select and poll.
 * @return True for a complete canonical record or enough noncanonical data.
 */
bool TerminalReadable() noexcept {
    ReceiveTerminalInterrupt();
    if (HasMode(kLocalCanonical)) {
        return g_terminal.count_ != 0;
    }
    const auto&    chars     = g_terminal.attributes_.chars_;
    const unsigned threshold = chars[kTimeChar] == 0 && chars[kMinChar] != 0 ? chars[kMinChar] : 1;
    return g_terminal.count_ >= threshold;
}

/**
 * @brief Reads one record or a bounded raw byte sequence.
 * @param thread Current process and timeout owner.
 * @param output User destination.
 * @param size Requested byte count.
 * @param nonblocking True for O_NONBLOCK.
 * @return Number of bytes copied, zero at EOF or timeout, an error or the I/O wait marker.
 */
int64_t ReadTerminal(Thread& thread, uintptr_t output, size_t size, bool nonblocking) noexcept {
    if (size == 0) {
        return 0;
    }
    if (const int status = BackgroundAccess(thread, kSigTtin); status != 0) {
        return status;
    }
    ReceiveTerminalInterrupt();
    const bool   canonical = HasMode(kLocalCanonical);
    const size_t limit     = size < kTransferSize ? size : kTransferSize;
    const bool   ready =
        canonical || nonblocking ? g_terminal.count_ != 0 : RawReadReady(thread, limit);
    if (!ready) {
        return nonblocking ? -kAgain : kWaitForIo;
    }

    uint8_t  bytes[kTransferSize];
    size_t   copied = 0;
    unsigned used   = 0;
    while (used < g_terminal.count_ && copied < limit) {
        const unsigned entry = g_terminal.input_[(g_terminal.head_ + used) % kInputCapacity];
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
    if (!thread.process_->space_.Write(output, bytes, copied)) {
        return -kFault;
    }
    g_terminal.head_ = (g_terminal.head_ + used) % kInputCapacity;
    g_terminal.count_ -= used;
    return copied;
}

/**
 * @brief Emits user bytes subject to background output policy.
 * @param thread Calling process.
 * @param input User input bytes.
 * @param size Requested byte count.
 * @return Count, error or blocking marker.
 */
int64_t WriteTerminal(Thread& thread, uintptr_t input, size_t size) noexcept {
    if (size != 0 && HasMode(kLocalStopOutput)) {
        if (const int status = BackgroundAccess(thread, kSigTtou); status != 0) {
            return status;
        }
    }
    uint8_t      bytes[kTransferSize];
    const size_t length = size < sizeof(bytes) ? size : sizeof(bytes);
    if (!thread.process_->space_.Read(bytes, input, length)) {
        return -kFault;
    }
    for (size_t index = 0; index < length; ++index) {
        Put(bytes[index]);
    }
    return length;
}

/**
 * @brief Checks ioctl arguments and transfers terminal state.
 * @param thread Calling thread and owner of the user buffers.
 * @param args File descriptor, operation and pointer or integer.
 * @return Signed syscall result.
 */
int64_t ControlTerminal(Thread& thread, const uint64_t* args) noexcept {
    Process&             process    = *thread.process_;
    const DescriptorKind descriptor = GetDescriptor(process, args[0]);
    if (descriptor == DescriptorKind::FREE) {
        return -kBadDescriptor;
    }
    if (descriptor != DescriptorKind::CONSOLE_IN && descriptor != DescriptorKind::CONSOLE_OUT) {
        return -kNotTty;
    }

    AddressSpace&   space   = process.space_;
    const uint64_t  request = args[1];
    const uintptr_t value   = args[2];
    if (request == kTcGet) {
        return space.Write(value, &g_terminal.attributes_, sizeof(TerminalAttributes)) ? 0
                                                                                       : -kFault;
    }
    if (request == kTtyGetSize) {
        constexpr uint16_t geometry[] = {24, 80, 0, 0};
        return space.Write(value, geometry, sizeof(geometry)) ? 0 : -kFault;
    }
    if (request == kTtyBytes) {
        ReceiveTerminalInterrupt();
        const int bytes = static_cast<int>(ReadableBytes());
        return space.Write(value, &bytes, sizeof(bytes)) ? 0 : -kFault;
    }
    if (request == kTtyGetGroup || request == kTtyGetSession || request == kTtySetGroup) {
        if (process.session_ != g_terminal.session_ || g_terminal.session_ == 0) {
            return -kNotTty;
        }
        if (request != kTtySetGroup) {
            const unsigned id =
                request == kTtyGetGroup ? g_terminal.foreground_ : g_terminal.session_;
            return space.Write(value, &id, sizeof(id)) ? 0 : -kFault;
        }
        if (const int status = BackgroundAccess(thread, kSigTtou); status != 0) {
            return status;
        }
        int group;
        if (!space.Read(&group, value, sizeof(group))) {
            return -kFault;
        }
        if (group <= 0) {
            return -kInvalid;
        }
        if (!TerminalGroupExists(g_terminal.session_, static_cast<unsigned>(group))) {
            return -kPermission;
        }
        g_terminal.foreground_ = static_cast<unsigned>(group);
        WakeIo();
        return 0;
    }

    if (request != kTcSet && request != kTcSetDrain && request != kTcSetFlush &&
        request != kTcFlush && request != kTcBreak) {
        return -kNotTty;
    }
    if (const int status = BackgroundAccess(thread, kSigTtou); status != 0) {
        return status;
    }
    if (request == kTcFlush) {
        if (value > 2) {
            return -kInvalid;
        }
        if (value != 1) {
            ReceiveTerminalInterrupt();
            FlushInput();
        }
        return 0;
    }
    if (request == kTcBreak) {
        if (value != 1) {
            return -kUnsupported;
        }
        DrainVirtConsole();
        return 0;
    }

    TerminalAttributes attributes;
    if (!space.Read(&attributes, value, sizeof(attributes))) {
        return -kFault;
    }
    if (attributes.line_ != 0 || attributes.control_ != kLineControl) {
        return -kUnsupported;
    }
    if (request != kTcSet) {
        DrainVirtConsole();
    }
    ReceiveTerminalInterrupt();
    SetAttributes(attributes, request == kTcSetFlush);
    return 0;
}

}  // namespace XOS::MiniOS::Detail
